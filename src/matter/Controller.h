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
class Controller : public ControllerApi
{
public:
    // 在构造 Controller 之前调用:部分 SDK 对象的构造函数就会打日志。
    static void ConfigureSdkLogging(const Options & options);

    CHIP_ERROR Init(const Options & options);
    void Shutdown();

    void SetNodeListener(NodeListener & listener);

    // ControllerApi
    void SendCommand(const NodeCommand & command, ResultCallback done) override;
    void Commission(CommissionRequest request, std::function<void(const std::string & error, uint64_t node)> done) override;
    void Subscribe(uint64_t node) override;
    void RemoveNode(uint64_t node, bool tryDevice, ResultCallback done) override;
    void Interview(uint64_t node, ResultCallback done) override;
    void WriteNodeLabel(uint64_t node, const std::string & name, ResultCallback done) override;
    void OpenCommissioningWindow(
        uint64_t node, std::function<void(const std::string & error, const std::string & manualCode, const std::string & qrCode)> done) override;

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
    PaaTrustStore mTrustStore;
    chip::Controller::DeviceCommissioner mCommissioner;
    bool mStackInitialized        = false;
    bool mFactoryInitialized      = false;
    bool mCommissionerInitialized = false;
};

} // namespace m2m
