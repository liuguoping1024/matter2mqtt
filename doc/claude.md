# matter-mqtt-server 架构建议

先澄清一点：Home Assistant 是 UI 和自动化平台，你真正要取代的是它背后的 **Matter Server 层**（python-matter-server / matter.js server）。做成 "Matter Controller + MQTT"，HA 仍可以通过 MQTT Discovery 接入，所以定位上更像 **zigbee2mqtt 的 Matter 版**，这个方向是合理的。

## 1. 总体架构

```
 Backend(HA / Node-RED / 自研云 ...)
            │  MQTT
   ┌────────▼─────────────────────────────┐
   │ matter-mqtt-server (C++ daemon)      │
   │ ┌──────────────┐  ┌────────────────┐ │
   │ │ MQTT Bridge  │  │ Converters     │ │  ← cluster ↔ JSON 映射
   │ │ topic/LWT/   │◄─┤ (light/plug/   │ │
   │ │ discovery    │  │ sensor/lock…)  │ │
   │ └──────┬───────┘  └───────┬────────┘ │
   │ ┌──────▼──────────────────▼────────┐ │
   │ │ Controller Core(命令队列+状态缓存)│ │
   │ │ CHIP DeviceCommissioner/Controller│ │
   │ └──────┬───────────────────────────┘ │
   └────────┼─────────────────────────────┘
      BlueZ │ UDP/IPv6 + mDNS(avahi)
   ┌────────▼──────┐   ┌───────────────┐
   │ WiFi 设备     │   │ OTBR + RCP    │── Thread 设备
   └───────────────┘   └───────────────┘
```

## 2. 与 connectedhomeip 的关系

- **不要直接 fork 修改 SDK**。把 connectedhomeip 作为 git submodule，固定到某个 release 分支，你的项目作为 out-of-tree 的 GN 工程（参考 `examples/build_overrides` 的做法），这样升级 SDK 的成本最低。
- 核心参考代码：
  - `examples/chip-tool`：commissioning、subscribe、命令调用的完整用法，尤其是 `interactive server` 模式
  - `src/controller/`：`DeviceCommissioner`、`CHIPDeviceController`、`CommissioningParameters`
  - `examples/fabric-admin`：长驻进程式 controller，结构更接近你的目标
  - `src/controller/python`：python-matter-server 的底层，可以看它怎么封装
- 语言选择：对你的背景，**C++ 直接链接 libCHIPController** 最合适（功能最完整、资源占用小、能跑在嵌入式 Linux 网关上）。代价是开发速度不如 matter.js 或 Python。

## 3. 分阶段路线（建议先走捷径验证）

| 阶段 | 内容 |
|---|---|
| M0（原型） | 用 `chip-tool interactive server`（WebSocket）加一个薄的 MQTT 胶水进程，先把 WiFi/Thread 配网和 OnOff/Level 控制跑通，验证 topic 设计 |
| M1 | 原生 C++ daemon：on-network、BLE+WiFi、BLE+Thread 配网；读、写、subscribe 并发布 MQTT |
| M2 | Converters、availability、bridge API、持久化、YAML 配置 |
| M3 | HA MQTT Discovery、Web UI、OTA Provider、Group、ICD 设备、多 Fabric |

## 4. MQTT 接口设计（对标 zigbee2mqtt）

```
matter2mqtt/bridge/state                 # online/offline（LWT，retained）
matter2mqtt/bridge/devices               # 设备清单（retained）
matter2mqtt/bridge/request/<action>      # commission / remove / open_window / rename ...
matter2mqtt/bridge/response/<action>
matter2mqtt/<friendly_name>              # 状态 JSON（retained）
matter2mqtt/<friendly_name>/set          # 控制
matter2mqtt/<friendly_name>/get          # 主动读取
matter2mqtt/<friendly_name>/availability
matter2mqtt/<friendly_name>/event        # 如按键事件
```

**建议做两层映射**：

1. **Raw 层**：基于 `src/app/zap-templates/zcl/data-model/chip/*.xml` 自动生成 `node/endpoint/cluster/attribute` 的通用读写。这样 cluster 覆盖是完整的，不会因为没写 converter 就用不了。
2. **Friendly 层**：按 Descriptor 里的 Device Type 匹配 converter，把常用设备（灯、插座、传感器、门锁、窗帘、温控）映射成 `{"state":"ON","brightness":128,"color_temp":300}` 这类扁平 JSON。这是 zigbee2mqtt 好用的关键。

## 5. 难点和坑

**Thread**
- Controller 必须能 IPv6 路由到 Thread 网络，所以需要 **OTBR（ot-br-posix + RCP）**，最好和 controller 同机部署。
- Thread 配网流程是：BLE 传 Thread dataset，dataset 从 OTBR 取（D-Bus 或 REST）。
- 主机要正确处理 RA 路由信息（`accept_ra_rt_info_max_plen`），mDNS 依赖 OTBR 的 SRP server 和 advertising proxy，宿主机要有 avahi。
- 多个 border router 的场景要提前考虑。

**WiFi**
- 配网用 BLE（BlueZ + CHIP 的 Linux BLE 实现），已入网设备则通过 multi-admin（Open Commissioning Window）。
- 跨 VLAN 时 mDNS 和 IPv6 多播会出问题，要在部署文档里说明。

**核心工程问题**
- **线程模型**：CHIP 是单事件循环，所有 SDK 调用必须通过 `ScheduleWork` 或 `LockChipStack` 切到 Matter 线程。建议设计一个命令队列，MQTT 回调只投递任务，不直接调 SDK。
- **Fabric 与证书存储**：Root CA、NOC、IPK 一旦丢失，设备只能重置，必须有备份机制。
- **PAA 信任库**：量产设备用 production PAA，开发设备需要 test PAA，要做成可配置。
- **Subscription 管理**：设备端订阅数有限（规范要求每 Fabric 至少 3 个），所以每个节点用一个包含多路径的 subscription，不要为每个 cluster 单独订阅。
- **Availability**：用 subscription 超时和重订阅回调判断在线，同时要正确处理 min/max interval。
- **电池设备（ICD/LIT）**：需要 Check-In 协议支持，不要一开始就做，但数据结构要预留。
- **Bridged Node（Aggregator）**：Hue 之类的桥接设备会在多个 endpoint 下暴露子设备，设备模型要支持。

## 6. 技术选型建议

- MQTT：`paho.mqtt.cpp` 或 `mosquitto` 客户端库
- JSON：`nlohmann/json`
- 配置：YAML（`yaml-cpp`）
- 应用层设备注册表：SQLite（Fabric 凭据仍交给 CHIP 的 `PersistentStorageDelegate`，不要混用）
- 部署：systemd 或 Docker（需要 host network、BlueZ D-Bus、avahi socket，OTBR 单独容器）

## 7. 动手前先做的两件事

1. 调研一下现有项目（matterbridge、python-matter-server、matter.js server、chip-tool 的各类封装），确认没有可以直接复用的 "Matter → MQTT" 方案，也能借鉴它们踩过的坑。SDK 版本和 Matter 规范版本（1.4/1.5）也建议你确认当前最新的稳定分支再锁定。
2. 先做 M0 原型，用 chip-tool 的 interactive server 验证配网流程和 topic 设计，再决定是否值得投入原生 C++ 实现。

如果你愿意，我可以接着帮你细化其中一块，比如 C++ daemon 的目录结构和 GN 工程模板，或者 topic 的 JSON schema 与 converter 的数据结构设计。