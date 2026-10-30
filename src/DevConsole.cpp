#include "DevConsole.h"

#include "common/Log.h"
#include "matter/Commands.h"

#include <platform/CHIPDeviceLayer.h>

#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>
#include <thread>

namespace m2m {

namespace {

// 命令:add <node> | state <node> | on|off|toggle <node> <ep> | level <node> <ep> <0-254>
//       hs <node> <ep> <0-254> <0-254> | xy <node> <ep> <0-65535> <0-65535> | ct <node> <ep> <mireds>
void Handle(Controller & controller, DeviceModel & model, const std::string & line)
{
    char name[16] = {};
    unsigned long long node = 0;
    unsigned endpoint = 0;
    unsigned arg1     = 0;
    unsigned arg2     = 0;
    const int fields  = sscanf(line.c_str(), "%15s %llu %u %u %u", name, &node, &endpoint, &arg1, &arg2);
    if (fields < 2)
    {
        return;
    }

    if (strcmp(name, "add") == 0)
    {
        if (model.AddNode(node))
        {
            CHIP_ERROR err = controller.Subscribe(node);
            Log(LogLevel::kInfo, "add node %llu: %s", node, err.AsString());
        }
        return;
    }
    if (strcmp(name, "state") == 0)
    {
        model.LogNodeState(node);
        return;
    }

    NodeCommand command{ NodeCommand::Type::kOn, node, static_cast<uint16_t>(endpoint) };
    command.arg1 = static_cast<uint16_t>(arg1);
    command.arg2 = static_cast<uint16_t>(arg2);
    if (strcmp(name, "on") == 0)
    {
        command.type = NodeCommand::Type::kOn;
    }
    else if (strcmp(name, "off") == 0)
    {
        command.type = NodeCommand::Type::kOff;
    }
    else if (strcmp(name, "toggle") == 0)
    {
        command.type = NodeCommand::Type::kToggle;
    }
    else if (strcmp(name, "level") == 0 && fields >= 4)
    {
        command.type = NodeCommand::Type::kMoveToLevel;
    }
    else if (strcmp(name, "hs") == 0 && fields >= 5)
    {
        command.type = NodeCommand::Type::kMoveToHueSaturation;
    }
    else if (strcmp(name, "xy") == 0 && fields >= 5)
    {
        command.type = NodeCommand::Type::kMoveToColor;
    }
    else if (strcmp(name, "ct") == 0 && fields >= 4)
    {
        command.type = NodeCommand::Type::kMoveToColorTemperature;
    }
    else
    {
        Log(LogLevel::kWarning, "unknown console command: %s", line.c_str());
        return;
    }

    std::string text = line;
    CHIP_ERROR err   = controller.Send(command, [text](CHIP_ERROR error) {
        Log(error == CHIP_NO_ERROR ? LogLevel::kInfo : LogLevel::kError, "command \"%s\": %s", text.c_str(), error.AsString());
    });
    if (err != CHIP_NO_ERROR)
    {
        Log(LogLevel::kError, "cannot send \"%s\": %s", line.c_str(), err.AsString());
    }
}

} // namespace

void StartDevConsole(Controller & controller, DeviceModel & model)
{
    std::thread([&controller, &model] {
        std::string line;
        while (std::getline(std::cin, line))
        {
            chip::DeviceLayer::PlatformMgr().LockChipStack();
            Handle(controller, model, line);
            chip::DeviceLayer::PlatformMgr().UnlockChipStack();
        }
    }).detach();
}

} // namespace m2m
