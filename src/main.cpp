// M1 骨架:只验证能链接 CHIP 控制器库并初始化协议栈。

#include <controller/CHIPDeviceControllerFactory.h>
#include <lib/support/CHIPMem.h>
#include <lib/support/logging/CHIPLogging.h>
#include <platform/CHIPDeviceLayer.h>

using namespace chip;

int main(int argc, char * argv[])
{
    CHIP_ERROR err = Platform::MemoryInit();
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(NotSpecified, "MemoryInit failed: %" CHIP_ERROR_FORMAT, err.Format());
        return 1;
    }

    err = DeviceLayer::PlatformMgr().InitChipStack();
    if (err != CHIP_NO_ERROR)
    {
        ChipLogError(NotSpecified, "InitChipStack failed: %" CHIP_ERROR_FORMAT, err.Format());
        return 1;
    }

    ChipLogProgress(NotSpecified, "matter2mqtt: CHIP stack initialized");

    DeviceLayer::PlatformMgr().Shutdown();
    Platform::MemoryShutdown();
    return 0;
}
