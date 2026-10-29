# matter

Controller Core:命令队列、配网(含 BLE 锁)、读/写/调用/订阅。

唯一直接调用 CHIP SDK 的一层。MQTT 线程只投递命令,由 Matter 线程在 `ScheduleWork`/`LockChipStack` 下调用 SDK。
