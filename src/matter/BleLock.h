#pragma once

namespace m2m {

// Hub 上 BLE 不能同时给 supervisor 和 Matter 配网用,见 doc/architecture.md「BLE 共存」。
// supervisor 支持 AcquireBle / ReleaseBle 之前恒为成功。
bool AcquireBle();
void ReleaseBle();

} // namespace m2m
