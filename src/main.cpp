#include "common/Log.h"
#include "common/Options.h"
#include "matter/Controller.h"
#include "model/DeviceModel.h"
#include "mqtt/Bridge.h"

#include <lib/core/CHIPError.h>
#include <platform/CHIPDeviceLayer.h>

#include <atomic>
#include <csignal>
#include <functional>
#include <pthread.h>
#include <unistd.h>

using namespace m2m;

namespace {

std::atomic<bool> sRestartRequested{ false };

void RunPosted(intptr_t context)
{
    auto * work = reinterpret_cast<std::function<void()> *>(context);
    (*work)();
    delete work;
}

// MQTT 线程不直接碰 SDK,把工作投递到 Matter 线程。
void PostToMatterThread(std::function<void()> work)
{
    auto * heapWork = new std::function<void()>(std::move(work));
    CHIP_ERROR err  = chip::DeviceLayer::PlatformMgr().ScheduleWork(RunPosted, reinterpret_cast<intptr_t>(heapWork));
    if (err != CHIP_NO_ERROR)
    {
        Log(LogLevel::kError, "cannot post work to the Matter thread: %s", err.AsString());
        delete heapWork;
    }
}

} // namespace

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

    // bridge/request/restart:正常退出后返回非 0,由 systemd 的 Restart=on-failure 拉起。
    Bridge bridge(options, controller, model, PostToMatterThread, [] {
        sRestartRequested = true;
        kill(getpid(), SIGTERM);
    });
    model.SetObserver(&bridge);
    if (!bridge.Start())
    {
        controller.Shutdown();
        return 1;
    }

    for (uint64_t node : model.Nodes())
    {
        controller.Subscribe(node);
    }

    // Matter 线程。之后对 SDK 的调用都要经 ScheduleWork 或 LockChipStack。
    err = chip::DeviceLayer::PlatformMgr().StartEventLoopTask();
    if (err != CHIP_NO_ERROR)
    {
        Log(LogLevel::kError, "cannot start event loop: %s", err.AsString());
        bridge.Stop();
        controller.Shutdown();
        return 1;
    }

    int signal = 0;
    sigwait(&signals, &signal);
    Log(LogLevel::kInfo, "received signal %d, shutting down", signal);

    bridge.Stop();
    err = chip::DeviceLayer::PlatformMgr().StopEventLoopTask();
    if (err != CHIP_NO_ERROR)
    {
        Log(LogLevel::kError, "cannot stop event loop: %s", err.AsString());
    }
    controller.Shutdown();
    return sRestartRequested ? 1 : 0;
}
