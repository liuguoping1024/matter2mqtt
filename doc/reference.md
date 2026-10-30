# 参考项目分析

2026-10-30。源码浅克隆在 x300w 的 `/root/project/ref/`(不在本仓库,只读不运行):

| 项目 | 版本 | 说明 |
|---|---|---|
| [python-matter-server](https://github.com/home-assistant-libs/python-matter-server) | `4c820ed`(2026-06-23) | 基于 CHIP SDK 的 Python 绑定;已停止维护,由 matterjs-server 取代 |
| [thirdreality/matterjs-server](https://github.com/thirdreality/matterjs-server/tree/tr/feature/mqtt-bridge) `tr/feature/mqtt-bridge` | `089aa58`(2026-09-10) | 现有 matter2mqtt bridge,基于 matter.js |
| [zigbee2mqtt](https://github.com/Koenkk/zigbee2mqtt) | `344b6e0`(2026-10-02) | MQTT 接口风格的参照 |

## 启动参数与存储

### python-matter-server

| 参数 | 默认 | 说明 |
|---|---|---|
| `--storage-path` | `~/.matter_server` | 持久化目录 |
| `--vendorid` / `--fabricid` | `0xFFF1` / `1` | Fabric 的 Vendor ID、Fabric ID |
| `--port` / `--listen-address` | `5580` / 全部 | WebSocket |
| `--log-level` / `--log-level-sdk` / `--log-file` | `info` / `error` / 无 | SDK 日志级别单独设置 |
| `--primary-interface` | 无 | link-local 地址使用的网卡 |
| `--paa-root-cert-dir` | 包内 `credentials/development/paa-root-certs` | PAA 目录 |
| `--enable-test-net-dcl` | 关 | 额外信任 test-net DCL 的 PAA |
| `--bluetooth-adapter` | 无 | HCI 编号,给了才启用 BLE 配网 |
| `--ota-provider-dir`、`--log-node-ids`、`--disable-server-interactions` | | |

存储布局(与我们同为 CHIP SDK):

- `chip.json`:CHIP SDK 的 `PersistentStorageDelegate`(Fabric、NOC、密钥等)。
- `<compressed_fabric_id>.json`:节点数据,写前先复制为 `.json.backup`,读取失败时回退到备份;改动后**延迟 120 s** 批量写盘。
- 启动时从 DCL(production,可选 test-net)和 GitHub 拉取 PAA 写入 PAA 目录。

### matterjs-server

- 参数名沿用 python-matter-server,另加 `--default-fabric-label`、`--ble-proxy`、`--disable-dcl-seed`、`--disable-ota`、`--enable-time-sync`、`--disable-dashboard`、`--production-mode`、`--mqtt-url`、`--mqtt-prefix`(默认 `matter2mqtt`)、`--mqtt-client-id`(默认 `matter2mqtt`)等。
- **每个参数都有对应环境变量**,名为参数的大写下划线形式:`STORAGE_PATH`、`VENDOR_ID`、`MQTT_URL` 等。
- `--storage-path` 默认 `~/.matter_server`;存在 python-matter-server 的 `chip.json` 时可导入旧数据。
- `--log-level-sdk`、`--paa-root-cert-dir` 等已标记 deprecated(matter.js 不需要)。
- Hub 上现行参数(`matter2mqtt.service`):`--storage-path /var/lib/matter2mqtt --port 5580 --vendorid 4939 --fabricid 2 --default-fabric-label hubv3 --ble-proxy --enable-test-net-dcl --mqtt-url mqtt://user:pass@127.0.0.1:1883`。MQTT 密码在命令行里,本项目不得如此。

### matter2mqtt 建议

参数名与语义相同的沿用上面两者,运维脚本和习惯可以平移;每个参数有同名环境变量;密钥类只从配置文件读。优先级:命令行 > 环境变量 > 配置文件 > 默认值。

| 参数 | 环境变量 | 默认 | 说明 |
|---|---|---|---|
| `--config` | `CONFIG` | `<storage-path>/config.yaml`,不存在则跳过 | MQTT 用户名密码等只能放这里 |
| `--storage-path` | `STORAGE_PATH` | `/data/matter2mqtt` | 架构决议;开发板上可指定别处 |
| `--vendorid` / `--fabricid` | `VENDOR_ID` / `FABRIC_ID` | 待定 | Hub 现行 4939 / 2 |
| `--default-fabric-label` | `DEFAULT_FABRIC_LABEL` | 待定 | Hub 现行 `hubv3` |
| `--log-level` / `--log-level-sdk` / `--log-file` | 同名大写 | `info` / `error` / 无 | CHIP 是 C++,SDK 日志级别有意义,保留 |
| `--primary-interface` | `PRIMARY_INTERFACE` | 无 | |
| `--bluetooth-adapter` | `BLUETOOTH_ADAPTER` | `0` | |
| `--paa-root-cert-dir` | `PAA_ROOT_CERT_DIR` | 随包安装目录 | 默认带 CHIP 仓库的 production PAA |
| `--enable-test-net-dcl` | `ENABLE_TEST_NET_DCL` | 关 | |
| `--mqtt-url` / `--mqtt-prefix` / `--mqtt-client-id` | 同名大写 | `mqtt://127.0.0.1:1883` / `matter2mqtt` / `matter2mqtt` | URL 中不带密码 |

不要的:`--port`、`--listen-address`(没有 WebSocket)、`--ble-proxy`、`--disable-dashboard`、OTA 上传相关。

存储目录下:CHIP 平台与控制器的持久化文件、SQLite 设备库、配置文件。设备库参照 python-matter-server 延迟批量写,Fabric/证书即时写。

## 订阅与可用性

| 项 | python-matter-server | matterjs-server | matter2mqtt |
|---|---|---|---|
| 订阅路径 | 全通配属性 + 全部事件 | 全通配 | 全通配属性(M1 不订事件) |
| 上报间隔 | floor 1 s(ICD 0),ceiling Wi-Fi/Thread 60 s、Thread 休眠设备 600 s | 由 matter.js 决定 | floor 1 s,ceiling 60 s |
| 判离线 | 重订阅失败 2 次 | Connected 变 Reconnecting 后 3 分钟宽限 | 断开后 60 s 宽限;失败次数不可靠,设备不通时一次 CASE 超时要 80 s |
| 加速恢复 | mDNS 看到设备时 `TriggerResubscribeIfScheduled` | matter.js 内部处理 | 等待封顶 60 s;mDNS 触发以后再说 |
| 状态写盘 | 全部属性存 JSON,延迟 120 s | matter.js 存储 | 状态只在内存 |

设备状态的 MQTT 属性转换见 `packages/mqtt-bridge/src/DeviceState.ts`:照度 `10^((v-1)/10000)` 取整;温湿度除以 100 保留 2 位;电量除以 2;色相 0-360、饱和度 0-100、x/y 4 位小数;多个 endpoint 有同名属性时才加 `_<endpoint>`。

## MQTT 接口差距

现有 bridge 的 MQTT 接口是 WebSocket 接口的子集(其文档「Relation to the WebSocket API」一节),诊断、ACL、绑定、ICD、拓扑、原始读写等只在 WebSocket 上。本项目不做 WebSocket,这些功能若需要,只能在 MQTT 上补。

### 现有 bridge 已有(M1 线级兼容)

`commission`、`commission_mode`、`wifi_credentials`、`wifi_ssid`、`wifi_password`、`thread_dataset`、`restart`、`device/remove`、`device/interview`、`device/rename`、`device/share`、`device/ota_update/check`、`device/ota_update/update`,共 13 个,代码与文档一致。

### zigbee2mqtt 有、现有 bridge 没有

| zigbee2mqtt | Matter 对应 | 建议 |
|---|---|---|
| `bridge/event`(`device_joined`/`device_interview`/`device_leave`/`device_announce`) | 配网完成、interview、移除、重新上线 | M2,前端靠它刷新 |
| `bridge/health`、`health_check` | 进程内存、运行时间、MQTT/CHIP 状态 | M2 |
| `backup` | 打包存储目录(Fabric 根证书/NOC/IPK 丢失等于设备全部重置) | M2,架构风险已列 |
| `options`(运行时改配置,如 `log_level`) | 同 | M2 |
| `bridge/logging` | 同 | M2,可选 |
| 设备状态里的 `last_seen`、`linkquality` | 最后一次报告时间;Thread 可取 LQI/RSSI | M2,配合可用性判断 |
| `bridge/devices` 里的 `definition.exposes` | 各节点属性的类型、单位、可写性 | M2,给 HA 之外的前端用;现有 bridge 只有 `onoff_endpoints` |
| `group/*`、`bridge/groups`、`group/members/*` | Matter Groups | M3 |
| `device/bind`/`unbind`/`binds/clear` | Binding cluster + ACL | M3 |
| `device/ota_update/schedule`/`unschedule`/`update/abort` | 同 | M3 |
| `networkmap` | Thread 拓扑(OTBR、Thread Network Diagnostics) | M3 |
| `device/options`、`device/configure`、`device/reporting/*` | 订阅参数等 | 按需 |
| `permit_join`、`touchlink/*`、`install_code/add`、`converter/*`、`extension/*` | 无 | 不做 |

### 现有 bridge 只在 WebSocket 上提供

| WebSocket 命令 | 建议 |
|---|---|
| `read_attribute`、`write_attribute`、`device_command` | Raw 层,M3(已在里程碑) |
| `get_matter_fabrics`、`remove_matter_fabric` | 多管理员:查看/移除设备上的其他生态(Apple、Google 等)。M2,用户换平台时需要 |
| `ping_node`、`get_node_ip_addresses` | M2,排错用 |
| `set_loglevel`、`get_loglevel` | 并入 `options` |
| `get_all_credentials`、命名凭据列表、`remove_thread_dataset` | 现 MQTT 只有一组 `default`;按需 |
| `discover`(列出可配网设备) | 会触发 BLE 扫描,受 BLE 锁约束;按需 |
| `get_thread_diagnostics`、`get_thread_border_routers`、`get_network_topology` | 并入 `networkmap`,M3 |
| `set_acl_entry`、`set_node_binding` | M3 |
| `register_icd`、`get_icd_state` 等 | M3 |
| `initiate_ota_upload`(本地固件上传) | 按需 |
| 事件 `node_added`、`node_removed`、`node_updated`、`endpoint_added`、`node_event` | 并入 `bridge/event`;Matter 事件(如按键)可映射为状态里的 `action` 属性(zigbee2mqtt 做法) |

### 与 zigbee2mqtt 的差异(保持现状)

- 可用性:现有 bridge 是纯字符串 `online`/`offline`,zigbee2mqtt 是 `{"state":"online"}`。线级兼容以 `mqtt_api.md` 为准。
- 设备 topic 用 node_id,zigbee2mqtt 用 friendly_name;见架构「别名」。
