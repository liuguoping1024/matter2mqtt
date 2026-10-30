#pragma once

#include <controller/CHIPDeviceController.h>

#include <cstdint>
#include <functional>

namespace m2m {

struct NodeCommand
{
    enum class Type
    {
        kOn,
        kOff,
        kToggle,
        kMoveToLevel,            // arg1 = level
        kMoveToHueSaturation,    // arg1 = hue, arg2 = saturation (0-254)
        kMoveToColor,            // arg1 = x, arg2 = y (0-65535)
        kMoveToColorTemperature, // arg1 = mireds
    };

    Type type;
    uint64_t node;
    uint16_t endpoint;
    uint16_t arg1           = 0;
    uint16_t arg2           = 0;
    uint16_t transitionTime = 0; // 单位 0.1 s
};

// done 在 Matter 线程回调。在 Matter 线程(或持 LockChipStack)调用。
CHIP_ERROR SendCommand(chip::Controller::DeviceCommissioner & commissioner, const NodeCommand & command,
                       std::function<void(CHIP_ERROR)> done);

} // namespace m2m
