# matter2mqtt

基于 connectedhomeip 的 C++ Matter Controller 守护进程,通过 MQTT 对外提供设备管理与控制,替换现有 matterjs-server 的 matter2mqtt bridge。

## 文档

- `doc/architecture.md`:架构决议,以它为准。
- `doc/board-armbian.md`:开发板实测环境。
- `doc/m0.md`:M0 验证记录(chip-tool 编译、配网、订阅、PSS、BLE 共存调研)。
- `doc/plan.md`:实施计划(M1 各步骤与验收、启动参数、存储、PAA 证书)。
- `doc/todo.md`:待办。
- `doc/reference.md`:python-matter-server、matterjs-server、zigbee2mqtt 的启动参数、存储与 MQTT 接口对比;源码在 x300w 的 `/root/project/ref/`。
- `doc/claude.md`、`doc/openai.md`、`doc/deepseek.md`:形成决议前的顾问意见,只作背景。
- 线级兼容的 MQTT 接口规范不在本仓库:[thirdreality/matterjs-server](https://github.com/thirdreality/matterjs-server/tree/tr/feature/mqtt-bridge) 的 `tr/feature/mqtt-bridge` 分支 `docs/mqtt_api.md`(英文版为准)。该接口参照 zigbee2mqtt,只在配网、凭据等 zigbee2mqtt 没有的地方自行定义。

## 编译

- `TARGET=armbian|buildroot scripts/build.sh`:编 matter2mqtt,输出 `out/<TARGET>/`。
- `TARGET=armbian|buildroot scripts/build-chip-tool.sh`:编 chip-tool。
- `TARGET=armbian|buildroot scripts/deploy.sh`:部署程序与内置 PAA 到开发板(`/usr/local/bin/matter2mqtt`、`/usr/share/matter2mqtt/paa/`)。
- 工具链与路径见 `scripts/toolchain.sh`;CHIP 源码默认 `/root/project/chip-build/src`(v1.6.1.0,已 bootstrap),产品 SDK 默认 `/root/linuxbox/sdk_a113x_2025r1`。

## 规则

- commit message 和 PR 描述中不得添加任何 Claude 署名,包括 `Co-Authored-By: Claude ...` 和 "Generated with Claude Code"。
- git 作者:`guoping.liu <guoping.liu@3reality.com>`。
- 不在开发板上编译 connectedhomeip;编译在 x86_64 编译服务器上进行,开发板只做部署和测试。
- 做内存(PSS)验收时不要用 VS Code Remote 连接开发板。

## 环境

| 机器 | 用途 | 说明 |
|---|---|---|
| x300w | 编译服务器 | Debian 12 bookworm x86_64,28 GB 内存,NVMe 900 GB |
| TRHub-V3 开发板 | 部署、测试 | Armbian bookworm aarch64,`root@192.168.66.8` |
| 产品 | 最终目标 | Buildroot,`sdk_a113x_2025r1`,gcc 10.2 / glibc 2.31 |
