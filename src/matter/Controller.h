#pragma once

#include "Commands.h"
#include "Commissioning.h"
#include "CredentialsIssuer.h"
#include "NodeEvents.h"
#include "PaaTrustStore.h"
#include "Subscriptions.h"
#include "common/Options.h"

#include <controller/CHIPDeviceController.h>
#include <credentials/GroupDataProviderImpl.h>
#include <credentials/PersistentStorageOpCertStore.h>
#include <crypto/PersistentStorageOperationalKeystore.h>
#include <crypto/RawKeySessionKeystore.h>
#include <platform/KvsPersistentStorageDelegate.h>

namespace m2m {

// CHIP 协议栈与 Commissioner。Init 和 Shutdown 在事件循环未运行时调用。
class Controller
{
public:
    // 在构造 Controller 之前调用:部分 SDK 对象的构造函数就会打日志。
    static void ConfigureSdkLogging(const Options & options);

    CHIP_ERROR Init(const Options & options);
    void Shutdown();

    // 可在任意线程调用(读 OTBR 时会阻塞),完成后在 Matter 线程回调 done。
    CHIP_ERROR Commission(const std::string & code, CommissionNetwork network, Commissioning::DoneCallback done);

    // 以下在 Matter 线程(或持 LockChipStack)调用。
    void SetNodeListener(NodeListener & listener);
    CHIP_ERROR Subscribe(uint64_t node);
    CHIP_ERROR Send(const NodeCommand & command, std::function<void(CHIP_ERROR)> done);

    uint8_t GetFabricIndex() const { return mCommissioner.GetFabricIndex(); }

private:
    CHIP_ERROR InitCommissioner(const Options & options);
    void LoadTrustStore(const Options & options);

    chip::KvsPersistentStorageDelegate mStorage;
    chip::PersistentStorageOperationalKeystore mOperationalKeystore;
    chip::Credentials::PersistentStorageOpCertStore mOpCertStore;
    chip::Crypto::RawKeySessionKeystore mSessionKeystore;
    chip::Credentials::GroupDataProviderImpl mGroupDataProvider;
    CredentialsIssuer mIssuer;
    Commissioning mCommissioning;
    Subscriptions mSubscriptions;
    std::string mWifiSsid;
    std::string mWifiPassword;
    PaaTrustStore mTrustStore;
    chip::Controller::DeviceCommissioner mCommissioner;
    bool mStackInitialized        = false;
    bool mFactoryInitialized      = false;
    bool mCommissionerInitialized = false;
};

} // namespace m2m
