# 实施计划

2026-10-30 制定。决议见 `architecture.md`,参考项目对比见 `reference.md`。每一步都在开发板上跑通、验收后再进入下一步。

## M1

### 第 1 步:启动参数、Controller 初始化、持久化

- 启动参数、环境变量、配置文件,见下文「启动参数」。
- 初始化 CHIP 协议栈与 Commissioner;Fabric 默认 Vendor ID 4939、Fabric ID 2、标签 `hubv3`。
- 运营证书由 `src/matter/CredentialsIssuer` 签发,不用 chip-tool 的 `ExampleOperationalCredentialsIssuer`(公开测试 IPK、2031 年到期、注明不可用于生产)。根密钥存于存储目录(备份见 M2)。
- PAA 信任库:内置目录 + `--paa-root-cert-dir`,见下文「PAA 证书」。M1 只用本地证书,不联网。
- 验收:首次启动生成 Fabric;重启后 Fabric ID、compressed fabric id 不变;存储目录之外不写文件;测一次空载 PSS。
- 结果(2026-10-30,开发板):以上均通过,`kill -9` 后 Fabric 也不变。空载 PSS 4.5 MB(RSS 12 MB,chip-tool 同口径 37.6 MB);开发板同时用于开发 supervisor(VS Code Remote、Claude Code 常驻,swap 已满),只算粗测,RSS 可作上限;正式验收放到 M2 两档内存验收,用空闲的板子做。strip 后 1.19 MB(产品版 1.15 MB)。
- 尚未用真实设备验证:随机 IPK、不到期证书、不用 ICAC 的证书链,第 2 步配网时验证。`--primary-interface` 与 `--mqtt-*` 目前只解析,未使用。

### 第 2 步:配网

- BLE + Wi-Fi、BLE + Thread、on-network(`network_only`)。
- Wi-Fi 凭据来自配置;Thread dataset 默认从 OTBR REST 读取(`GET /node/dataset/active`,`Accept: text/plain`)。
- BLE 配网失败自动重试(M0 遇到过一次中途断开)。
- BLE 锁:先实现接口,supervisor 未支持前恒为成功;见 `architecture.md`「BLE 共存」。
- 在 MQTT 接入前,用临时的命令行入口触发配网,仅供开发。
- 验收:把 M0 的三台灯配到本程序的 Fabric。它们现在在 chip-tool 的 Fabric 上,可以用 chip-tool `pairing open-commissioning-window` 开配网窗口,本程序作为第二个管理员加入,不必恢复出厂,同时验证了多管理员。
- CHIP 的配网流程不写 Fabric 标签,配网成功后单独发 `UpdateFabricLabel`。
- 结果(2026-10-30,开发板),on-network 通过:三台灯(2 台 Wi-Fi、1 台 Thread)都一次成功,各 4~7 秒;设备上读回 Vendor 4939、Fabric 2、标签 `hubv3`,node id 依次为 1、2、3。`SendComplete` 走 CASE,说明随机 IPK、不到期证书、无 ICAC 的证书链设备都接受。
- 未测:BLE + Wi-Fi、BLE + Thread(含 OTBR 读 dataset)、失败重试、超时。这些要恢复出厂并用 BLE,要避开开发板上 supervisor 的开发。

### 第 3 步:读写与订阅

- 每节点一个全通配路径的订阅;断线后自动重订阅,等待封顶 60 s。
- 状态缓存;属性值变化时才向上通知(Wi-Fi 灯每 2 s 一次报告)。
- 命令:OnOff、LevelControl、ColorControl。
- 可用性:区分最后已知状态、可达性、状态是否过期。
- 验收:三台灯开关、调光、调色;设备断电再上电后订阅自动恢复;连续运行 24 小时 PSS 不增长。
- 设备清单存 SQLite(`<storage>/devices.db`),只缓存 `mqtt_api.md` 11 个 cluster 用到的属性,其余丢弃。`src/DevConsole.cpp` 是开发用的 stdin 控制台,第 4 步移除。
- 结果(2026-10-30,开发板,用板上防火墙只屏蔽 1 号灯来模拟掉线):
  - 三台灯开关、调光、HS / XY / 色温都成功,常驻时命令约 30 ms 响应,新状态由订阅即时推回;重启后从数据库恢复并自动重新订阅。
  - 双向屏蔽 25 s:17 s 发现断开,解除后 3 s 恢复,未误报离线。
  - 只屏蔽设备发来的包 25 s:一次 CASE 要等约 80 s 超时才重来(推测是设备把重发当重复包忽略,双向屏蔽时没有这个现象),60 s 宽限期满报了离线。接着又屏蔽 100 s,解除后 21 s 恢复。没有单独测过长时间双向断开。
  - 3 节点常驻 PSS 约 7.5 MB(RSS 13 MB,chip-tool 同口径 38.5 MB),仍属粗测,见第 1 步。
- 真实拔电(1 号灯):断开后 60 s 报离线,插电后自动恢复,灯状态保持;其他两台不受影响。
- 未测:长时间双向断网、连续 24 小时(第 4 步完成后做)。电池设备尚未处理:应按 ThreadNetworkDiagnostics 的 RoutingRole 与 ICD 把 ceiling 放宽到 600 s、floor 改 0(python-matter-server 的做法),目前手上没有这类设备。

### 第 4 步:MQTT

- MQTT 客户端用 libmosquitto(产品 Buildroot 已有 2.0.x)。
- topic、13 个 bridge 命令、11 个 cluster 的属性转换,与 `mqtt_api.md` 线级兼容。
- LWT、retained、`transaction` 回显;HA Discovery 与 commission UI topic 由配置开关控制,默认关。
- 验收:同一批设备,本程序与现有 matterjs-server bridge 各发布一遍,用 `mosquitto_sub -v` 录下来逐条对比 topic 与 payload。
- 设计(读完 `packages/mqtt-bridge` 后,2026-10-30):
  - 库:libmosquitto、cJSON,产品 sysroot 与开发板都有。mosquitto 回调线程只投递,由 Matter 线程处理;投递函数由 main 注入,`mqtt/` 不 include CHIP 头文件。
  - 分层:`mqtt/` 放连接、topic、bridge 命令;`model/` 放状态转换(`DeviceState.ts`)、`set` 解析(`SetCommands.ts`、`MoveStepCommands.ts`、`ColorInput.ts`)、颜色换算(`ColorMath.ts`)。`NodeCommand` 移到不依赖 CHIP 的头文件,并补上 move/step/enhanced 系列命令。
  - 保留的行为:每次(重)连接重发全部 retained;设备消失时清 retained;`bridge/response` 回显 `transaction`;裸值 payload 保留原始数字;多 endpoint 同名属性才加 `_<endpoint>`;`set` 命令顺序为关灯在先、开灯在后。
  - 与现有 bridge 的差异:MQTT 密码不能写在 URL 里;明确指定的 Wi-Fi 凭据与 Thread dataset 存 SQLite;没指定时 Wi-Fi 读本机当前连接的网络(`nmcli`)并记下来,dataset 每次从 OTBR 读;`bridge/info` 多一个 `wifi` 字段(`configured`、`ssid`、`status`:`ok`、`no_tool`、`not_connected`、`unsupported_security`、`read_failed`),前端据此提醒用户。
  - Wi-Fi 灯每 2 s 一次的空心跳不触发发布,同时要接 `NotifySubscriptionStillActive` 更新最后上报时间。
  - 开发板上用单独的 `--mqtt-prefix` 测试:broker 上还留着旧 bridge 的 `matter2mqtt/#` retained,不要动。
  - OTA(2026-10-30 决定):`device/ota_update/check`、`update` 在 M1 返回 `not supported yet`,状态里的 `update` 属性照常上报已安装版本与设备升级状态;真正的升级放到 M2。
  - 结果(2026-10-30,开发板,前缀 `m2mdev`):
    - 状态、availability、`bridge/*` 发布正常;`set` 的各种写法(JSON、裸值、`/set/<属性>`、`/<endpoint>/set`、HS/XY/hex/色温预设、`transition`、`brightness_step`)都生效;未知属性只记警告。
    - bridge 命令:配网(走网络)、移除后 retained 清空且设备上只移除本 Fabric、改名、分享(设备窗口确实打开)、interview、`restart`(退出码 1,systemd 拉起)、错误信息、`transaction` 回显都通过。
    - HA Discovery:22 条实体;关闭开关重启后自动清掉,不碰其他前缀的 retained。
    - LWT:`kill -9` 后 broker 代发 offline。空闲 30 s 只有 1 条消息(状态真的变了),Wi-Fi 灯的心跳不产生 MQTT 消息。
    - 3 节点常驻 PSS 约 8 MB(RSS 14 MB),仍属粗测。程序 1.38 MB,产品版 1.34 MB。
  - 与现有 bridge 的其他差异:`get` 直接发缓存,不再读设备(订阅一直在);只支持 `mqtt://`;`is_bridge` 恒为 false(Bridged Node 在 M3);启动后到订阅建立前的几秒,设备是 `offline`。
  - 注意:HA 发现的 topic 不带前缀。以 `matter2mqtt` 前缀、开关关闭的状态首次运行时,会清掉旧 bridge 留在 broker 上的发现消息(它们引用同一前缀),需要 HA 的话要打开 `homeassistant-discovery`。
  - 长时间运行(2026-10-30 18:37 ~ 11-02 10:00,63 小时,`scripts/soak.py`,开发板,3 盏灯):每分钟一条命令,共 3797 条,全部在设备上报里核对到位,失败 0;进程重启 0 次,没有掉线;匿名内存 2016 → 2044 kB,文件描述符 16、线程 4 不变,没有泄漏迹象;板子空闲时 PSS 约 9.2 MB(RSS 14 MB)。只核对设备上报的状态,不代表灯实际亮了;期间没有发生断网,不能代替恢复测试。
  - 未测:与现有 bridge 逐条对比(需要同时跑 matterjs-server,约 190 MB,要避开 supervisor 开发);BLE 路径。
  - 实现顺序:连接与状态发布 → `set`/`get` → bridge 命令 → HA Discovery 与 commission UI topic(默认关)。

## M2

- OTA:OTA Provider、DCL 查询、`device/ota_update/*`。需要打开服务端交互(`enableServerInteractions`),内存与行为要重新验证。
- PAA 从 DCL 后台同步、DAC 吊销集,见下文「PAA 证书」。
- MQTT 接口补充:`bridge/event`、`bridge/health` 与 `health_check`、`backup`、`options`(含日志级别)、状态中的 `last_seen`、`bridge/devices` 中的属性描述(类似 zigbee2mqtt 的 `exposes`)、多管理员(查看/移除设备上的其他 Fabric)、`device/ping`。topic 命名先写设计稿,与现有 bridge 风格一致。
- availability、`device/*` 管理命令、Buildroot package、两档内存验收(1G / 512M)。
- supervisor 加 BLE 锁后联调,并做 BLE 并发实测(`todo.md`)。

## M3

分组、绑定、OTA 定时与中止、Thread 拓扑(`networkmap`)、Raw 层(原始读写/命令)、ICD、更多 cluster(门锁、窗帘、温控)、Bridged Node、friendly_name、Dashboard。

## 启动参数

参数名与语义沿用 python-matter-server / matterjs-server。每个参数有同名环境变量(大写下划线)。优先级:命令行 > 环境变量 > 配置文件 > 默认值。MQTT 用户名密码只能写在配置文件里。

| 参数 | 环境变量 | 默认 |
|---|---|---|
| `--config` | `CONFIG` | `<storage-path>/config.yaml`,不存在则跳过 |
| `--storage-path` | `STORAGE_PATH` | `/data/matter2mqtt` |
| `--vendorid` | `VENDOR_ID` | `4939` |
| `--fabricid` | `FABRIC_ID` | `2` |
| `--default-fabric-label` | `DEFAULT_FABRIC_LABEL` | `hubv3` |
| `--log-level` | `LOG_LEVEL` | `info` |
| `--log-level-sdk` | `LOG_LEVEL_SDK` | `error` |
| `--log-file` | `LOG_FILE` | 无(输出到 stderr,由 journald 收集) |
| `--primary-interface` | `PRIMARY_INTERFACE` | 无 |
| `--bluetooth-adapter` | `BLUETOOTH_ADAPTER` | `0` |
| `--paa-root-cert-dir` | `PAA_ROOT_CERT_DIR` | 无(内置目录总是加载) |
| `--enable-test-net-dcl` | `ENABLE_TEST_NET_DCL` | 关 |
| `--mqtt-url` | `MQTT_URL` | `mqtt://127.0.0.1:1883`,不带密码 |
| `--mqtt-prefix` | `MQTT_PREFIX` | `matter2mqtt` |
| `--mqtt-client-id` | `MQTT_CLIENT_ID` | `matter2mqtt` |

配置文件格式倾向 YAML(与 zigbee2mqtt 的 `configuration.yaml` 一致;产品 Buildroot 已有 libyaml),实现时确认。

## 存储

`--storage-path` 下:

| 内容 | 写入时机 |
|---|---|
| CHIP 平台与控制器持久化(Fabric、NOC、密钥、计数器):`chip_kvs`、`chip_config.ini`、`chip_counters.ini`、`chip_factory.ini` | 即时(临时文件 + fsync + rename) |
| SQLite 设备库(节点、名称、上次的结构信息) | 参照 python-matter-server,改动后延迟批量写 |
| `paa/`:从 DCL 下载的 PAA(M2) | 同步时 |
| `config.yaml`(可选) | 不写,只读 |

状态缓存只在内存。文件名实现时定。

## PAA 证书

目标:不联网也能给商用设备配网(类似 iPhone;Android 要临时下载证书,实验室网络不好时没法用)。联网时再自动更新。

信任库由以下几部分合并而成:

| 来源 | 位置 | 说明 |
|---|---|---|
| 内置 | 安装目录,如 `/usr/share/matter2mqtt/paa/production/`(只读) | 打包时放入最新快照。随软件安装,恢复出厂也不丢 |
| 内置 test-net | `/usr/share/matter2mqtt/paa/test/` | 仅 `--enable-test-net-dcl` 时加载,开发设备用 |
| 下载 | `<storage-path>/paa/`(可写) | M2:后台从 DCL 同步 |
| 用户指定 | `--paa-root-cert-dir` | 例如实验室自己的测试 PAA |

- 内置快照:编译服务器上用 CHIP 的 `credentials/fetch_paa_certs_from_dcl.py` 从 DCL 拉取;拉不到时用 CHIP 仓库自带的快照(v1.6.1.0 为 75 个,2026-07-09)。直接装成只读目录,不必压缩包首次解压:效果相同,而且少一个首次运行步骤。Armbian 开发板部署时用同样的目录结构打 tar 包。
- 同步(M2):启动后延迟一段时间再同步,之后每天一次;失败按退避重试;**同步永远不阻塞配网**,离线时只用已有证书。新增的下载;DCL 上被撤销的从下载目录删除,并写入撤销列表,覆盖内置快照中的同名证书。上次成功同步的时间在 `bridge/health` 中可见。
- DAC 吊销集同样处理:内置用 `credentials/generate_revocation_set.py` 生成的快照,M2 起后台更新。
- CHIP 自带的 `FileAttestationTrustStore` 只接受一个目录。实现一个信任库类,用 CHIP 的 `LoadAllX509DerCerts` 依次加载上面几个目录,再去掉撤销列表中的证书。
- CD(Certification Declaration)签名证书 CHIP 已内置,不需要处理。
