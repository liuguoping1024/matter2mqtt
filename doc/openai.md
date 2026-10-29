明白了。那这个项目的定位需要重新定义。

你不是要给 Home Assistant 增加 Matter 支持，也不是要用 C++ 重写 matter.js 的一部分。你要做的是一个**独立的 Matter 控制中心，用 `connectedhomeip` 作为底层协议栈，同时提供 MQTT 作为主要的设备管理和控制接口**。

换句话说，你希望用一个服务取代：

- **Home Assistant**：不再需要它承担设备管理、状态维护和控制入口。
- **matter.js**：不再需要额外运行一个 Matter Controller 实现。
- **Mosquitto**：可以继续作为独立的 MQTT Broker，不需要把 Broker 也重新实现。

最终架构应该是：

```text
                 用户应用 / 自动化 / 其他服务
                             │
                            MQTT
                             │
                     ┌───────▼────────┐
                     │   Mosquitto    │
                     │  MQTT Broker   │
                     └───────┬────────┘
                             │
                ┌────────────▼────────────┐
                │    matter-mqtt-server   │
                │                         │
                │  Matter Device Manager  │
                │  Commissioning Manager  │
                │  Device Registry        │
                │  Attribute Subscriptions│
                │  Command Dispatcher     │
                │  State & Event Publisher│
                │                         │
                ├─────────────────────────┤
                │  connectedhomeip        │
                │  Matter Controller      │
                └────────────┬────────────┘
                             │
                   IPv6 / Matter / UDP
                      ┌──────┴──────┐
                      │             │
                   Wi-Fi          Thread
                      │             │
                 Matter 设备    Thread BR
                                    │
                                Matter 设备
```

这里的核心区别是：**`matter-mqtt-server` 本身就是 Matter Controller，也是设备管理服务。MQTT 是它对外提供的控制平面，而不是一个附加的适配器。**

## 一、重新定义项目目标：替代的是两个完整系统

从技术职责上看，Home Assistant 和 matter.js 并不是完全相同的东西。

Home Assistant 提供设备管理、状态模型、自动化和用户交互等能力；Matter Server 则承担 Matter Controller 的职责。官方架构中，Home Assistant 通过 WebSocket 与独立的 Matter Server 通信。[Home Assistant](https://www.home-assistant.io/integrations/matter?utm_source=chatgpt.com)

你要做的事情，是把这些能力重新组织成一个独立服务：

| 能力 | 新项目负责吗？ | 实现方式 |
|---|---|---|
| Matter Controller | 是 | `connectedhomeip` |
| Wi-Fi Matter 设备控制 | 是 | Matter Controller |
| Thread Matter 设备控制 | 是 | Matter Controller + Thread Border Router |
| 设备配网 | 是 | Commissioning Manager |
| 设备注册与管理 | 是 | 自己实现 |
| 设备状态同步 | 是 | Matter 属性订阅 + 状态缓存 |
| MQTT API | 是 | 自己实现 |
| 自动化规则引擎 | 第一版不需要 | 后续按需求决定 |
| Web 管理界面 | 第一版不需要 | 后续按需求决定 |
| MQTT Broker | 否 | 继续使用 Mosquitto |
| Thread Border Router | 否 | 使用现有设备或独立部署 |

**我的核心建议：先做一个 Matter Controller Server，而不是一个完整的智能家居平台。**

先把设备管理和 MQTT API 做到可靠、完整。自动化、前端和其他功能都可以由上层应用实现。

## 二、架构上，我建议增加一个关键层：Device Model

我会把系统划分为四个层次。

```text
┌──────────────────────────────────────────────┐
│              External Applications           │
│          MQTT Clients / Automation           │
└──────────────────────┬───────────────────────┘
                       │ MQTT
┌──────────────────────▼───────────────────────┐
│                  MQTT API                    │
│       Commands / State / Events / Discovery  │
├──────────────────────────────────────────────┤
│                  Device Model                │
│                                              │
│   Device Registry                            │
│   Endpoint / Cluster / Attribute Model       │
│   State Cache                                │
│   Subscription Management                    │
│   Device Lifecycle                           │
├──────────────────────────────────────────────┤
│             Matter Controller                 │
│                                              │
│   Commissioning / CASE / Read / Write        │
│   Invoke / Subscribe / Event                 │
├──────────────────────────────────────────────┤
│               connectedhomeip                 │
└──────────────────────────────────────────────┘
```

为什么要单独设计 Device Model？

因为 Matter 的数据模型和 MQTT 的使用方式并不相同。

例如，Matter 设备可能具有多个 Endpoint，每个 Endpoint 支持不同的 Cluster。你需要把这些原始结构整理成适合 MQTT 客户端消费的设备模型。

如果 MQTT 处理代码直接调用底层 Matter API，后续每增加一种设备，就可能需要修改多个模块。

因此，我建议：

- Matter 层只负责协议交互。
- Device Model 负责设备、Endpoint、Cluster 和 Attribute 的统一管理。
- MQTT 层只处理外部请求和结果发布。

这样以后即使更换 MQTT 库，或者增加 HTTP API，也不需要重写 Matter Controller。

---

## 三、我认为第一版必须有的五个模块

### 1. Matter Controller

这是整个系统的核心，直接复用 `connectedhomeip`。

建议优先研究官方的 `CHIPDeviceController` 相关接口。官方头文件明确说明，该 Controller 可以与已经配网的设备通信，并要求应用提供持久化存储。[GitHub](https://github.com/project-chip/connectedhomeip/blob/master/src/controller/CHIPDeviceController.h?utm_source=chatgpt.com)

重点实现：

- Controller 初始化与关闭。
- Fabric 管理。
- 设备配网与移除。
- Attribute Read、Write。
- Cluster Command Invoke。
- Attribute 和 Event Subscription。

### 2. Device Registry

维护已经加入系统的设备。

至少需要保存：

```text
Device
├── Node ID
├── Fabric Index
├── Device Information
├── Endpoints
│   ├── Endpoint 1
│   │   ├── Supported Clusters
│   │   └── Attribute Cache
│   └── Endpoint 2
├── Reachability
└── Subscription Status
```

这里有一个重要细节：**Node ID 不是全球唯一的设备 ID。**

Node ID 的唯一性受到 Fabric 的约束。因此，如果未来需要支持多个 Fabric，内部设备主键就不能只使用 Node ID。

另外，数据库中的设备信息与 Matter 安全凭据必须区别处理。普通设备信息可以存放在 SQLite 中，但不能把 SQLite 当成 Matter 安全凭据的默认存储方案。

### 3. State Manager

负责维护设备的最新状态。

例如：

```json
{
  "node_id": "1234",
  "endpoint": 1,
  "cluster": "OnOff",
  "attributes": {
    "OnOff": true
  }
}
```

状态更新来源包括：

- 首次读取。
- 属性订阅报告。
- 命令执行后的读取。
- 设备重新连接后的状态恢复。

还需要明确区分三个概念：

1. 最后一次已知状态。
2. 当前设备是否可达。
3. 当前状态是否已经过期。

不能因为没有收到新报告，就直接认为设备已经离线。

### 4. MQTT API

我建议把 MQTT 设计成稳定的公开 API，而不是 Matter 内部实现细节的直接映射。

至少需要支持：

- 设备列表与设备详情。
- 配网请求与结果。
- 设备移除。
- 属性读取。
- 设备控制。
- 状态订阅。
- 事件上报。
- 错误码与请求关联 ID。

### 5. Persistence Manager

这部分不能省略。

官方 `chip-tool` 文档说明，其配置状态可以通过指定存储目录持久化；Controller 实现本身也需要持久化存储。[project-chip.github.io](https://project-chip.github.io/connectedhomeip-doc/development_controllers/chip-tool/chip_tool_guide.html?utm_source=chatgpt.com)

建议将持久化分成两部分：

| 数据类型 | 存储建议 |
|---|---|
| Matter Fabric、安全凭据及 Controller 状态 | 使用经过验证的 Matter 持久化实现 |
| 设备名称、MQTT 映射、用户配置 | SQLite |
| 可重建的设备状态缓存 | SQLite 或内存 |
| 运行日志 | 日志系统 |

尤其要避免把 Fabric 凭据、Node ID 分配和数据库更新设计成互不协调的操作，否则设备重启或配网中断时，容易出现数据库记录与实际 Matter 状态不一致的问题。

---

## 四、项目实施顺序，我会这样安排

### P0：验证官方 Controller

先使用官方 `chip-tool` 验证 Linux 环境，确认可以访问 Wi-Fi 和 Thread Matter 设备。

参考：[CHIP Tool 官方文档]([CHIP Tool Guide](https://project-chip.github.io/connectedhomeip-doc/development_controllers/chip-tool/chip_tool_guide.html?utm_source=chatgpt.com))。

### P1：实现自己的常驻服务

不要把 `chip-tool` 作为子进程后端。

直接调用 Controller API，建立自己的服务生命周期、事件处理和持久化机制。

### P2：接入 Mosquitto

实现最基本的 MQTT 命令和状态同步。

此时先支持 OnOff、LevelControl 等少数常用 Cluster，不需要一开始覆盖所有 Matter 设备类型。

### P3：补齐设备管理

实现配网、移除设备、状态恢复、离线检测、订阅恢复，以及异常情况下的恢复机制。

### P4：扩展数据模型

逐步支持温度传感器、门锁、窗帘、空调等更多设备类型。

对于无法识别或尚未实现专用处理逻辑的 Cluster，应保留原始 Attribute 和 Command 访问能力，而不是直接丢弃。

---

## 五、还有一个决定架构的问题：你打算支持多少个 Fabric？

这会直接影响项目设计。

例如，你可能遇到两种情况：

**方案 A：单 Fabric。**

所有设备都加入你自己的 Matter Fabric。实现简单，适合先构建一个独立控制中心。

**方案 B：多 Fabric。**

未来可能需要同时管理多个 Fabric，甚至管理不同控制器下的设备。这会涉及 Fabric 隔离、凭据管理、设备身份、权限和命令路由等更复杂的问题。

我的建议是：**第一版可以只支持一个 Fabric，但 Device Registry 和数据库结构应当为多 Fabric 留出空间。**

另外，Thread Border Router 的管理和 Thread 网络凭据管理是否也需要由这个项目负责，最好单独确定。支持 Thread Matter 设备控制，并不意味着必须自己实现 Thread 网络管理功能。

### 我的最终建议

项目定位可以写成：

> **matter-mqtt-server：基于 connectedhomeip 的独立 Matter Controller 服务，支持 Wi-Fi 和 Thread Matter 设备，提供 MQTT 原生 API，实现设备配网、生命周期管理、状态同步与控制。**

第一版不做 Home Assistant，不依赖 matter.js，不实现自己的 MQTT Broker，也不开发完整自动化引擎。

**如果这个定位符合你的预期，下一步最值得做的事情，就是研究 `connectedhomeip` 中 `chip-tool` 和 Controller API 的关系，确定如何把官方 Controller 能力提取为可长期运行的服务。** 这一步比先写 MQTT Topic 或数据库更重要。