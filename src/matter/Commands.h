#pragma once

#include "NodeEvents.h"

#include <controller/CHIPDeviceController.h>

#include <functional>

namespace m2m {

// 等 CASE 会话建好再执行 onConnected。在 Matter 线程(或持 LockChipStack)调用。
CHIP_ERROR WithConnectedDevice(chip::Controller::DeviceCommissioner & commissioner, chip::NodeId node,
                               std::function<void(chip::Messaging::ExchangeManager &, const chip::SessionHandle &)> onConnected,
                               std::function<void(CHIP_ERROR)> onFailure);

// done 在 Matter 线程回调。
CHIP_ERROR SendCommand(chip::Controller::DeviceCommissioner & commissioner, const NodeCommand & command,
                       std::function<void(CHIP_ERROR)> done);

} // namespace m2m
