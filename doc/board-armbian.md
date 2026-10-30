# 开发板环境(Armbian)

2026-10-29 在开发板上实测。产品 Buildroot 系统的数据另见 `architecture.md`。

## 系统

| 项 | 值 |
|---|---|
| 板型 | ThirdReality TRHub-V3(`BOARD=trhubv3`) |
| CPU | 4 × Cortex-A53(CPU part `0xd03`) |
| 内存 | 1.9 GB,zram swap 约 1 GB |
| 存储 | `/dev/mmcblk0p2` 29 GB |
| 系统 | ThirdReality 24.11 bookworm(Armbian),内核 6.6.158-current-meson64 |
| glibc / libstdc++ | 2.36 / 12.2.0 |
| 本机编译器 | gcc 12.2.0,cmake、git、Python 3.11 |
| 网络 | `wlan0` 192.168.66.8/24,带 IPv6 ULA;`wpan0` 为 Thread 接口 |

## 相关软件包

| 包 | 版本 |
|---|---|
| bluez | 5.66 |
| avahi-daemon / libavahi-client3 | 0.8 |
| libglib2.0-0 | 2.74.6 |
| libdbus-1-3 | 1.14.10 |
| libssl3 | 3.0.22 |
| libsqlite3-0 | 3.40.1 |
| mosquitto / libmosquitto1 | 2.0.11 |

板上只装了运行库,没有 `-dev` 头文件包。交叉编译用的 sysroot 在编译服务器上生成,不从板上拷。

## 内核

| 配置 | 值 | 用途 |
|---|---|---|
| `CONFIG_IPV6_ROUTE_INFO` | y | 接收 RA 中的 Route Information(Thread 前缀路由) |
| `CONFIG_IPV6_ROUTER_PREF` | y | |
| `CONFIG_IPV6_MULTIPLE_TABLES` | y | |
| `CONFIG_BT_LE` | y | |
| `CONFIG_BT_HCIUART` | m | |

`net.ipv6.conf.all.forwarding = 1`。

## 外设

- 蓝牙:`hci0`,UART 总线,UP RUNNING。Amlogic W1(W155S1),由 `amlogicw1-bt.service` 初始化;BT 5.0(HCI version 9)。`bluetoothd` 带 `--experimental` 运行。
  - LE Supported States 为 `FF FF FF 1F 00 00 00 00`:不支持「可连接广播 + 发起连接/中心角色」「外设 + 发起连接」,即不能一边作外设一边作中心。用 `hcitool cmd 0x08 0x001c` 读;`hciconfig hci0 lestates` 只解析前 29 位,看不出来。
- 串口:`/dev/ttyAML0`、`ttyAML1`、`ttyAML3`(Zigbee)、`ttyAML6`(Thread RCP),属组 `dialout`。

## 服务(实测时)

| 服务 | 状态 |
|---|---|
| `otbr-agent.service` | running,`wpan0` 已起 |
| `hubv3-otbr-agent.service` | active (exited) |
| `otbr-web.service` | 未运行 |
| `avahi-daemon` / `bluetooth` / `mosquitto` | running |
| `zigbee2mqtt.service` | 未运行 |
| `matter2mqtt.service`(matterjs-server + MQTT bridge) | disabled,未运行 |
| `matter-ble-proxy.service`(Python/bleak,为 matterjs-server 提供 BLE) | disabled,未运行 |
| `supervisor.service`(自研 `/usr/local/bin/supervisor`) | running。含 Hub 自身的 BLE Wi-Fi 配网,绕过 bluetoothd 直接用 HCI/ATT,见 `architecture.md`「BLE 共存」 |

## 访问

x300w 的 `/etc/ssh/ssh_config` 全局设了 `HostKeyAlgorithms ssh-rsa`,开发板不提供,需在 `~/.ssh/config` 加:

```
Host 192.168.66.8
    User root
    HostKeyAlgorithms +ssh-ed25519,rsa-sha2-512,rsa-sha2-256
```

x300w 与开发板之间走 Wi-Fi(`wlp3s0`),链路一阵一阵地丢包(同一时段 600 字节可能丢 60%,过一会儿 1400 字节又不丢),大文件传输常卡住。`scripts/deploy.sh` 用 rsync 断点续传加校验和,不会换上半截程序;卡住时等一会儿重试。

M0 的 chip-tool、PAA 与配网数据在 `/root/m0/`,见 `m0.md`。M1 测试用的存储目录是 `/root/m1/data`,三台灯已配到其中的 Fabric(node 1、2、5,5 号就是原来的 3 号灯)。测试配置 `data/config.yaml` 用前缀 `m2mdev`,库里存的 Wi-Fi 凭据是假的,测 BLE 前要重设。

开发板同时用于开发 supervisor,VS Code Remote 与 Claude Code 常驻,不要断开或结束它们。

## 内存

实测时整机 `used` 约 1.0 GB、`available` 约 945 MB。主要占用来自 VS Code Server 与 Claude Code,两者 RSS 合计约 1.2 GB,不是 Matter 或 Zigbee 服务。

- 做 PSS 验收时不要用 VS Code Remote 连接开发板,只用 ssh。
- 不要在开发板上编译 connectedhomeip:内存与速度都不够,且产物链接 glibc 2.36,不能用于 Buildroot 产品。
