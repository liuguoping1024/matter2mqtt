#pragma once

#include "matter/Controller.h"
#include "model/DeviceModel.h"

namespace m2m {

// 开发用:从 stdin 读命令操作设备。MQTT 接入后移除。
void StartDevConsole(Controller & controller, DeviceModel & model);

} // namespace m2m
