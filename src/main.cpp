#include "DevConsole.h"
#include "common/Log.h"
#include "common/Options.h"
#include "matter/Controller.h"
#include "model/DeviceModel.h"

#include <lib/core/CHIPError.h>
#include <platform/CHIPDeviceLayer.h>

#include <csignal>
#include <pthread.h>

using namespace m2m;

int main(int argc, char * argv[])
{
    Options options{};
    switch (ParseOptions(argc, argv, options))
    {
    case ParseStatus::kOk:
        break;
    case ParseStatus::kExit:
        return 0;
    case ParseStatus::kError:
        return 2;
    }

    LogLevel logLevel = LogLevel::kInfo;
    ParseLogLevel(options.logLevel.c_str(), logLevel);
    if (!LogInit(logLevel, options.logFile.empty() ? nullptr : options.logFile.c_str()))
    {
        return 1;
    }

    // 在创建任何线程之前屏蔽,这样信号只由下面的 sigwait 接收。
    sigset_t signals;
    sigemptyset(&signals);
    sigaddset(&signals, SIGINT);
    sigaddset(&signals, SIGTERM);
    pthread_sigmask(SIG_BLOCK, &signals, nullptr);

    Controller::ConfigureSdkLogging(options);

    Controller controller;
    CHIP_ERROR err = controller.Init(options);
    if (err != CHIP_NO_ERROR)
    {
        Log(LogLevel::kError, "initialization failed: %s", err.AsString());
        controller.Shutdown();
        return 1;
    }

    DeviceModel model;
    if (!model.Init(options.storagePath, controller.GetFabricIndex()))
    {
        controller.Shutdown();
        return 1;
    }
    controller.SetNodeListener(model);
    for (uint64_t node : model.Nodes())
    {
        err = controller.Subscribe(node);
        if (err != CHIP_NO_ERROR)
        {
            Log(LogLevel::kError, "cannot subscribe to node %llu: %s", static_cast<unsigned long long>(node), err.AsString());
        }
    }

    // Matter 线程。之后对 SDK 的调用都要经 ScheduleWork 或 LockChipStack。
    err = chip::DeviceLayer::PlatformMgr().StartEventLoopTask();
    if (err != CHIP_NO_ERROR)
    {
        Log(LogLevel::kError, "cannot start event loop: %s", err.AsString());
        controller.Shutdown();
        return 1;
    }

    if (!options.devCommission.empty())
    {
        CommissionNetwork network = CommissionNetwork::kAuto;
        if (options.devNetwork == "wifi")
        {
            network = CommissionNetwork::kWifi;
        }
        else if (options.devNetwork == "thread")
        {
            network = CommissionNetwork::kThread;
        }
        else if (options.devNetwork == "network-only")
        {
            network = CommissionNetwork::kNetworkOnly;
        }
        err = controller.Commission(options.devCommission, network, [&controller, &model](CHIP_ERROR error, chip::NodeId node) {
            if (error == CHIP_NO_ERROR && model.AddNode(node))
            {
                CHIP_ERROR subscribeError = controller.Subscribe(node);
                if (subscribeError != CHIP_NO_ERROR)
                {
                    Log(LogLevel::kError, "cannot subscribe to node: %s", subscribeError.AsString());
                }
            }
        });
        if (err != CHIP_NO_ERROR)
        {
            Log(LogLevel::kError, "cannot start commissioning: %s", err.AsString());
        }
    }

    StartDevConsole(controller, model);

    int signal = 0;
    sigwait(&signals, &signal);
    Log(LogLevel::kInfo, "received signal %d, shutting down", signal);

    err = chip::DeviceLayer::PlatformMgr().StopEventLoopTask();
    if (err != CHIP_NO_ERROR)
    {
        Log(LogLevel::kError, "cannot stop event loop: %s", err.AsString());
    }
    controller.Shutdown();
    return 0;
}
