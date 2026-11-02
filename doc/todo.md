# 待办

## BLE

- [ ] 并发实测:supervisor BLE Wi-Fi 配网广播期间做 Matter BLE 配网,记录现象。见 `architecture.md`「BLE 共存」。
- [ ] supervisor 重构:当前安全不过关,需要重构。重构时一并:
  - 加 BLE 锁(`AcquireBle` / `ReleaseBle`,D-Bus,持有者退出自动释放);
  - BLE 配网改走 BlueZ D-Bus(`LEAdvertisingManager1`、`GattManager1`),不再绕过 bluetoothd。

## M0 遗留

- [ ] 设备增多后复测 chip-tool / daemon 的 PSS。
- [ ] 正式 PSS 验收要用没有其他开发任务的板子:192.168.66.8 同时在开发 supervisor,不能断开 VS Code Remote。
- [ ] 查明 node 1 第二次配网在 `SendTrustedRootCert` 后 BLE 被断开的原因(日志 `/root/m0/pair2.log`)。

## M1 遗留

- [ ] 10-30 周末测试前发现一盏灯实物不亮,但上报在线且 ON;周末之后三盏都正常,未复现,原因不明。`soak.py` 只核对上报,发现不了这种情况。
- [ ] 与现有 bridge 逐条对比 topic 和 payload(需要同时跑 matterjs-server)。
- [ ] 电池设备的订阅参数(ceiling 600 s,ICD floor 0),需要测试设备。

## 工程

- [ ] connectedhomeip 改为 git submodule(当前 `third_party/connectedhomeip` 是指向 `CHIP_ROOT` 的软链接)。
