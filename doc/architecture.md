# matter2mqtt 架构方案

综合 `claude.md` / `openai.md` / `deepseek.md` 后的决议。

## 定位

基于 `connectedhomeip` 的独立 Matter Controller 守护进程(C++),通过 MQTT 对外提供设备管理与控制。
对标 zigbee2mqtt 的 Matter 版,对外 MQTT 接口与现有 matterjs-server 的 matter2mqtt bridge 线级兼容,topic 风格向 zigbee2mqtt 靠拢。

不含:自动化引擎、WebSocket API、MQTT Broker(Mosquitto)、Thread Border Router(本机 OTBR)。
Dashboard 以后做,且只作为 MQTT 客户端,不进入本进程。

文中的 `mqtt_api.md` 指 [thirdreality/matterjs-server](https://github.com/thirdreality/matterjs-server/tree/tr/feature/mqtt-bridge) 仓库 `tr/feature/mqtt-bridge` 分支的 `docs/mqtt_api.md`,不在本仓库。
该接口本身参照 zigbee2mqtt,只在配网、Wi-Fi/Thread 凭据等 zigbee2mqtt 没有的地方自行定义。

## 目标平台与资源

| 项 | 值 |
|---|---|
| SoC | Amlogic A113X,aarch64,4 核 |
| 内存 | 第一步 1G,后续 512M |
| 存储 | eMMC 8G,`/data` 为独立 ext4 分区 |
| 无线 | W1:WiFi(SDIO) + BT(UART,BlueZ) |
| 子板 | 2 颗 BL706:Zigbee `/dev/ttyAML3`,Thread RCP `/dev/ttyAML6`,均走 UART |
| 产品系统 | Buildroot,基于 `sdk_a113x_2025r1`(Amlogic 官方 5.4 内核) |
| 开发/验证系统 | Armbian 24.11(bookworm,glibc 2.36,内核 6.6) |

产品 SDK 的工具链:外部 ARM gcc 10.2,glibc 2.31,带 C++。systemd 作 init。
已启用的相关包:BlueZ5、D-Bus、GLib2、avahi-daemon、SQLite、OpenSSL、mosquitto、`otbr-agent`。
`otbr-agent` 无 D-Bus,REST 监听 8081,mDNS 使用 OpenThread 自带实现。
开发板(Thread RCP `/dev/ttyAML6`)2026-10-29 实测 `otbr-agent` 在运行,matterjs-server 与 zigbee2mqtt 未运行;内存主要被 VS Code Server 与 Claude Code 占用。详见 `board-armbian.md`。

### 内存基线

2G 开发板上的单次快照(运行约 23 小时,PSS 口径,入网节点数未记录):

| 进程 | PSS |
|---|---|
| node(matterjs-server 与 zigbee2mqtt 合计,两个进程同名) | 约 316 MB |
| matter-ble-proxy(Python) | 约 31 MB |
| 整机 `used` | 450 MB |

- 按 RSS 比例粗估,matterjs-server 约 190 MB、z2m 约 120 MB,**不是直接测量值**。
- 验收一律用 PSS(`/proc/<pid>/smaps_rollup`),不用 RSS。
- 目标:Matter 栈(daemon + BLE)PSS ≤ 40 MB。
- M0 实测 chip-tool(3 节点各一个订阅,运行 3 分钟)PSS 38.5 MB,每增加一个节点不到 1 MB。其中约 30 MB 是 chip-tool 启动时注册全部 cluster 命令对象产生的堆,原生 daemon 没有这部分,预计余量较大,M1 实测确认。详见 `m0.md`。
- BLE 由 CHIP 自己完成,不再需要 matter-ble-proxy(约 31 MB)。
- 1G 板的基线待补测。

## 关键决策

| 项 | 决议 | 来源 |
|---|---|---|
| 语言 | C++17,直接链接 libCHIPController。不用 Rust:纯 Rust 实现(如 rs-matter)以设备端为主,控制器侧的 BLE 配网、Thread、设备证书校验不成熟,商用设备兼容性未经验证;用 Rust 包装 C++ SDK 成本高、收益小 | 已确认 |
| SDK 集成 | git submodule 固定 release(当前 v1.6.1.0),out-of-tree GN 工程,不改 SDK | claude |
| 起步 | 先用官方 `chip-tool` 在目标板上验证 BLE + Wi-Fi/Thread 入网,再写原生 daemon;不以 chip-tool 子进程作为后端。chip-tool 只作参考(证书签发、存储、PAA 加载等可摘抄),不复用其命令框架 | openai + claude |
| 构建 | GN(与 CHIP 相同,直接依赖 CHIP 的 GN target),`custom` 工具链 + sysroot 交叉编译;不假设宿主发行版;所有路径可配置。见 `scripts/toolchain.sh` | 已确认(原定 CMake,2026-10-30 改为 GN) |
| 启动参数 | 参数名与语义沿用 python-matter-server / matterjs-server,每个参数有同名环境变量;MQTT 密码只从配置文件读。默认 Vendor ID 4939、Fabric ID 2、Fabric 标签 `hubv3`(与 Hub 现行一致)。详见 `plan.md` | 已确认 |
| 编译主机 | x86_64 编译服务器 x300w(Debian 12 bookworm,28 GB 内存)。开发板不做本机编译(资源不足,且产物链接 glibc 2.36,不能用于 Buildroot) | 已确认 |
| mDNS | CHIP 使用 avahi 后端(`chip_mdns="platform"`;CHIP 在 Linux 上默认是自带的 `minimal`) | 已确认 |
| BLE | M1 必须支持,走 BlueZ(D-Bus/GLib);与 supervisor 的 BLE 配网互斥,见「BLE 共存」;BLE 配网失败要重试 | 已确认 |
| PAA 信任库 | 内置 PAA 快照(只读,随软件安装),离线即可配网;M2 起联网后台从 DCL 同步增删,不阻塞配网;另可用 `--paa-root-cert-dir` 追加。不带则商用设备在证书校验一步失败。详见 `plan.md` | 已确认 |
| MQTT 接口范围 | 现有 bridge 的 MQTT 只是其 WebSocket 接口的子集。M1 只做现有 13 个命令(线级兼容);M2、M3 按 `reference.md` 的对比补充 | 已确认 |
| 状态上报 | 设备报告只在属性值变化时转成 MQTT 发布(实测 Wi-Fi 设备把订阅 MaxInterval 压到 2 s) | M0 |
| 配网凭据 | Thread:默认从本机 OTBR REST 读 active dataset。Wi-Fi:默认读本机当前连接的网络(`nmcli`,产品 Buildroot 也有),读到后存入设备库下次直接用(换 Wi-Fi 要恢复出厂,不会过期);没有 `nmcli` 或没连 Wi-Fi 时每 60 s 重查,并在 `bridge/info` 的 `wifi` 字段告诉前端原因。`thread_dataset`、`wifi_*` 命令或配置文件明确指定时覆盖。密码明文存在 600 权限的设备库(与现有 bridge 相同),不打日志 | 已确认 |
| 内核 | 产品线固定 Amlogic 5.4,不升级 | 已确认 |
| 分层 | Matter 层 / Device Model 层 / MQTT 层,互不越界 | openai |
| 数据模型 | Friendly 层先手写覆盖现有 11 个 cluster,行为对齐 `mqtt_api.md`;Raw 层(通用读写)后做,可表驱动 | 已调整 |
| 设备主键 | 内部 `(fabric_index, node_id)`,第一版单 Fabric 但库表预留。`unique_id`/serial 只存储,不当主键(厂商实现不一致) | 已确认 |
| Fabric 证书 | 自己签发(`src/matter/CredentialsIssuer`):每个 Fabric 随机 IPK;RCAC 直接签 NOC,不用 ICAC;证书不设到期时间(99991231235959Z),生效时间固定为 2021-01-01,不依赖 Hub 时钟。这些一旦下发到设备就不能改,改了要重新配网 | 已确认 |
| 持久化 | Fabric/证书走 CHIP `PersistentStorageDelegate`(平台 KVS,写盘带 fsync);CHIP 写死在 `/tmp` 的路径用 `include/CHIPProjectAppConfig.h` 重定向到 `--storage-path`,不改 SDK;设备表/配置走 SQLite;状态缓存在内存;数据放 `/data/matter2mqtt`,控制写频率 | 已调整 |
| 存量设备 | 不迁移 matter.js 存储,设备重新入网 | 已确认 |
| 线程模型 | MQTT 回调只投递命令到队列,由 Matter 线程在 `ScheduleWork`/`LockChipStack` 下调用 SDK | claude |
| 订阅 | 每节点一个全通配路径的订阅(floor 1 s,ceiling 60 s),不按 cluster 分别订阅,不需要的属性丢弃。规范只保证每个订阅 3 条路径,超过时设备可能拒绝;python-matter-server 与 matter.js 也用通配。自动重订阅的等待封顶 60 s(SDK 默认最长 92 分钟) | 已确认(原定多路径,2026-10-30 改) |
| 可用性 | 区分:最后已知状态 / 可达性 / 状态是否过期;不因无报告判定离线。订阅断开后 60 s 宽限期内未恢复才判离线(matter.js 做法,它用 3 分钟);启动后从未连上的节点直接判离线 | openai,时长已调整 |
| 别名 | 第一步 topic 段为 node_id 十进制串(与 `mqtt_api.md` 一致);`device/rename` 只写设备 NodeLabel,不改 topic,暂无独立别名库。能否改用 friendly_name(含重新入网后的名字回绑)后续评估 | 已确认 |
| 守护进程 | matter2mqtt 与将来的 C/C++ z2m 保持两个独立进程,共用代码放 `common/` 静态库 | 已确认 |

## 分层

```
MQTT clients
    │
┌───▼──────────────────────────────┐
│ mqtt/     MQTT Bridge            │ topic、LWT、request/response
├──────────────────────────────────┤
│ model/    Device Model           │ Registry、State Cache、Converters
├──────────────────────────────────┤
│ matter/   Controller Core        │ 命令队列、Commissioning、Read/Write/Invoke/Subscribe
├──────────────────────────────────┤
│ connectedhomeip (submodule)      │
└──────────────────────────────────┘
```

依赖方向只能自上而下;`mqtt/` 不得 include CHIP 头文件。

`common/`(MQTT 连接与 LWT、request/response 与 `transaction` 关联、设备清单发布、配置、日志)不依赖 CHIP,先放本仓库,z2m C++ 版需要复用时再拆。
HA Discovery 与 commission UI topic 放在 `mqtt/` 内的独立模块,不进入 Device Model。

## MQTT Topic

前缀默认 `matter2mqtt`,可配置。

```
matter2mqtt/bridge/state                   # {"state":"online|offline"}, LWT, retained
matter2mqtt/bridge/info                    # retained
matter2mqtt/bridge/devices                 # 设备清单, retained
matter2mqtt/bridge/request/<command>       # commission / device/remove / device/rename / device/share ...
matter2mqtt/bridge/response/<command>      # {"status":"ok|error","data":{},"transaction":".."}
matter2mqtt/<node>                         # 状态 JSON, retained
matter2mqtt/<node>/set
matter2mqtt/<node>/set/<property>
matter2mqtt/<node>/<endpoint>/set
matter2mqtt/<node>/get
matter2mqtt/<node>/availability            # online|offline, retained
```

- `<node>` 第一步为 node_id 十进制串;改用 friendly_name 后续评估,见关键决策「别名」。

- Request 可带 `transaction`,Response 原样回显(与 zigbee2mqtt 一致)。
- 设备命令不设逐设备 response,以状态 topic 确认结果。
- 状态只有一个聚合 JSON,不按 endpoint 分 topic;多 endpoint 同名属性加 `_<endpoint>` 后缀。
- 属性名、单位和换算对齐 `mqtt_api.md`(温湿度 /100、照度、电量 /2、contact 语义等)。
- 密码与 Thread dataset 只发布掩码,明文不上 MQTT。
- MQTT 凭据从配置文件读取,不放命令行参数。

### 配置开关

| 开关 | 默认 | 作用 |
|---|---|---|
| `homeassistant.discovery` | 关 | 发布 HA MQTT Discovery |
| `bridge.commission_ui_topics` | 关 | 发布 `commission_status` / `commission_mode` / `wifi_ssid` / `thread_dataset` 等 retained topic |

两者为前期缺乏测试手段时的临时支持,调试镜像可打开。

## BLE 共存

Hub 上 supervisor(自研,Buildroot 产品版同一份,源码可改)用 BLE 做 Hub 自身的 Wi-Fi 配网,matter2mqtt 用 BLE 给 Matter 设备配网。

- 硬件限制:W1 蓝牙控制器不支持「可连接广播 + 发起连接/中心角色」和「外设角色 + 发起连接」,两种配网只能分时进行,与软件实现无关。广播同时扫描是支持的,冲突在连接阶段。实测数据见 `m0.md`。
- 两者时机通常分开。需要处理的只有:新机自动配网(将来可能取消)期间,用户发起 Matter BLE 配网。
- matter2mqtt 只在 `commission`(非 `network_only`)时使用 BLE,不做后台扫描。

方案:由 supervisor 仲裁一把 BLE 锁,在其 D-Bus 接口上增加:

| 方法 | 作用 |
|---|---|
| `AcquireBle(owner, reason)` | 成功,或返回忙及当前持有者 |
| `ReleaseBle()` | 归还 |

- matter2mqtt:`commission` 开始前申请,被占用则回复 `status: error`(`ble_busy`),不强行配网;结束(成功、失败、超时)后归还。
- supervisor:双击按键或自动配网时若锁被 matter2mqtt 持有,则等待归还或拒绝,并用指示灯提示。
- supervisor 监视持有者的 D-Bus 名称,持有者退出即自动释放,避免锁死。
- supervisor 目前绕过 bluetoothd(原始 HCI 广播 + 自己监听 ATT),bluetoothd 看不到它的广播。有锁之后不急于改;以后改为 BlueZ D-Bus(`LEAdvertisingManager1`、`GattManager1`)便于统一调度和排错。
- Hub 上不运行 Home Assistant 蓝牙集成(它持续扫描并会复位适配器)。

## 里程碑

各阶段的具体步骤与验收标准见 `plan.md`。

- M0: 验证,不写 daemon。2026-10-29 在 Armbian 开发板上完成,记录见 `m0.md`。
  - [x] 用产品 SDK 的工具链能交叉编译出 chip-tool(验证 gcc 10.2 / glibc 2.31):CHIP 无改动通过。
  - [x] 目标板上用 chip-tool 验证 BLE+Wi-Fi、BLE+Thread,OnOff 控制、订阅。on-network 未单独测。测试期间不用 VS Code Remote 连接开发板,以免占用内存。
  - [x] avahi 与 OTBR 自带 mDNS 在 5353 上共存(功能验证,未做长时间测试)。
  - [x] BlueZ 5.66 满足 CHIP 要求(Armbian);产品 SDK 为 5.79(Amlogic 版),未在产品系统上实测。
  - [x] 实测 chip-tool(3 个设备)的 PSS:38.5 MB。
  - [x] `GET /node/dataset/active` 带 `Accept: text/plain` 返回十六进制 TLV。
- M1: 原生 daemon:Controller 初始化、持久化、BLE+Wi-Fi+Thread 配网、读/写/订阅;覆盖现有 11 个 cluster(OnOff、LevelControl、ColorControl、照度、温度、湿度、占用、BooleanState、PowerSource、OTA Requestor、BasicInformation);发布 MQTT,与 `mqtt_api.md` 线级兼容。
- M2: OTA(提前自 M3)、availability、`device/*` 管理命令、配置文件、Buildroot package、两档内存验收(1G / 512M)。
- M3: 更多 cluster(门锁、窗帘、温控)、Raw 层、Group、ICD、多 Fabric、Bridged Node、friendly_name 与名字回绑、Dashboard(独立 MQTT 客户端)。

## 风险与约束

- 编译: 产品版依赖 Amlogic SDK 工具链(gcc 10.2)与 Buildroot sysroot,x300w 上在 `/root/linuxbox/sdk_a113x_2025r1`。SDK 里部分路径写死了原编译机的 `/home/br`,脚本绕开,见 `scripts/toolchain.sh`。
- Thread: 需要 OTBR + RCP 与 controller 网络互通;宿主机需 avahi,并正确处理 RA 路由。Matter 栈与 OTBR 同时运行的内存需在 M0 实测。
- mDNS 冲突: OTBR 用 OpenThread 自带 mDNS,CHIP 用 avahi。M0 功能验证可共存,长时间运行未测。
- 工具链偏老: 产品 SDK 为 gcc 10.2 / glibc 2.31,开发机 Armbian 为 glibc 2.36。CHIP v1.6.1.0 用 gcc 10.2 已无改动通过;升级 CHIP 版本时需重新验证。Armbian 版产物需要 glibc ≥ 2.34,不能直接用于产品;产品版产物可在 Armbian 上运行。
- BlueZ 版本: 产品 SDK 为 5.79,开发板为 5.66,BLE 行为以产品版为准复测。
- BLE 并发: W1 控制器不能同时做 Hub 配网(外设)与 Matter 配网(中心),靠 BLE 锁分时,见「BLE 共存」。supervisor 广播期间做 Matter 配网的实际现象未测。
- BLE 配网稳定性: M0 中一次配网在 `SendTrustedRootCert` 后被设备断开 BLE,重试成功,原因未查明。
- 内核 5.4: 为官方 SDK 内核,不升级。IPv6 路由、RA、组播行为按 5.4 验证。
- 串口: 内核 5.4 下实际为 `ttyS3`/`ttyS6`,靠 udev 规则提供 `ttyAMLx` 别名,路径需可配置。
- 持久化: 数据放 `/data/matter2mqtt`(bind mount 到服务目录的方式与现有服务一致),避免 eMMC 高频写。
- 凭据: 现有 matterjs-server 把 MQTT 密码放在命令行参数中,本项目不得如此。
- 现有 bridge 的 `bridge/devices` 以数字 node_id 为 id;node_id 在重新入网后会变化。
- 内存基线只有 2G 板的单次快照,1G 板与入网节点数缺失。
- Fabric 根证书/NOC/IPK 丢失等同设备需重置,需备份机制。
- PAA 信任库路径可配置(生产 / 测试)。
- 设备端订阅数有限,订阅数据要合并。
- ICD/LIT 需要 Check-In,M3 之前仅在数据结构上预留。
