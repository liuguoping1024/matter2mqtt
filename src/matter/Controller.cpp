#include "Controller.h"

#include "OtbrClient.h"
#include "StoragePaths.h"
#include "common/Log.h"

#include <controller/CHIPDeviceControllerFactory.h>
#include <credentials/CHIPCert.h>
#include <credentials/attestation_verifier/DefaultDeviceAttestationVerifier.h>
#include <data-model-providers/codegen/Instance.h>
#include <lib/core/CHIPError.h>
#include <lib/support/BytesToHex.h>
#include <platform/PlatformManager.h>
#include <lib/core/CHIPEncoding.h>
#include <lib/support/CHIPMem.h>
#include <lib/support/ScopedMemoryBuffer.h>
#include <lib/support/logging/CHIPLogging.h>
#include <platform/CHIPDeviceLayer.h>
#include <platform/KeyValueStoreManager.h>
#include <platform/internal/BLEManager.h>

using namespace chip;

namespace m2m {

namespace {

// 随软件安装的 PAA 快照,见 doc/plan.md「PAA 证书」。
constexpr char kBuiltinPaaDir[]     = "/usr/share/matter2mqtt/paa/production";
constexpr char kBuiltinTestPaaDir[] = "/usr/share/matter2mqtt/paa/test";

void LogRedirect(const char * module, uint8_t category, const char * format, va_list args)
{
    const char * tag = "D";
    if (category == Logging::kLogCategory_Error)
    {
        tag = "E";
    }
    else if (category == Logging::kLogCategory_Progress)
    {
        tag = "I";
    }
    LogWriteV(tag, module, format, args);
}

uint8_t SdkLogCategory(const std::string & level)
{
    if (level == "none")
    {
        return Logging::kLogCategory_None;
    }
    if (level == "progress")
    {
        return Logging::kLogCategory_Progress;
    }
    if (level == "detail")
    {
        return Logging::kLogCategory_Detail;
    }
    if (level == "automation")
    {
        return Logging::kLogCategory_Automation;
    }
    return Logging::kLogCategory_Error;
}

} // namespace

void Controller::LoadTrustStore(const Options & options)
{
    size_t count = mTrustStore.AddDirectory(kBuiltinPaaDir);
    Log(LogLevel::kInfo, "PAA: %zu from %s", count, kBuiltinPaaDir);
    if (options.enableTestNetDcl)
    {
        count = mTrustStore.AddDirectory(kBuiltinTestPaaDir);
        Log(LogLevel::kInfo, "PAA: %zu from %s", count, kBuiltinTestPaaDir);
    }
    if (!options.paaRootCertDir.empty())
    {
        count = mTrustStore.AddDirectory(options.paaRootCertDir.c_str());
        Log(LogLevel::kInfo, "PAA: %zu from %s", count, options.paaRootCertDir.c_str());
    }
    if (mTrustStore.Count() == 0)
    {
        Log(LogLevel::kWarning, "no PAA certificates loaded, commissioning will fail at device attestation");
    }
}

void Controller::ConfigureSdkLogging(const Options & options)
{
    Logging::SetLogRedirectCallback(LogRedirect);
    Logging::SetLogFilter(SdkLogCategory(options.logLevelSdk));
}

CHIP_ERROR Controller::Init(const Options & options)
{
    VerifyOrReturnError(InitStorageDirectory(options.storagePath), CHIP_ERROR_PERSISTED_STORAGE_FAILED);

    ReturnErrorOnFailure(Platform::MemoryInit());
    ReturnErrorOnFailure(DeviceLayer::PlatformMgr().InitChipStack());
    mStackInitialized = true;

#if CHIP_DEVICE_CONFIG_ENABLE_CHIPOBLE
    // Linux 下 BLE 默认是外设角色,控制器要中心角色。
    ReturnErrorOnFailure(DeviceLayer::Internal::BLEMgrImpl().ConfigureBle(options.bluetoothAdapter, true));
#endif

    ReturnErrorOnFailure(mStorage.Init(&DeviceLayer::PersistedStorage::KeyValueStoreMgr()));
    ReturnErrorOnFailure(mOperationalKeystore.Init(&mStorage));
    ReturnErrorOnFailure(mOpCertStore.Init(&mStorage));

    mGroupDataProvider.SetStorageDelegate(&mStorage);
    mGroupDataProvider.SetSessionKeystore(&mSessionKeystore);
    ReturnErrorOnFailure(mGroupDataProvider.Init());
    Credentials::SetGroupDataProvider(&mGroupDataProvider);

    chip::Controller::FactoryInitParams factoryParams;
    factoryParams.fabricIndependentStorage = &mStorage;
    factoryParams.operationalKeystore      = &mOperationalKeystore;
    factoryParams.opCertStore              = &mOpCertStore;
    factoryParams.sessionKeystore          = &mSessionKeystore;
    factoryParams.groupDataProvider        = &mGroupDataProvider;
    factoryParams.dataModelProvider        = app::CodegenDataModelProviderInstance(&mStorage);
    factoryParams.enableServerInteractions = false;
    ReturnErrorOnFailure(chip::Controller::DeviceControllerFactory::GetInstance().Init(factoryParams));
    mFactoryInitialized = true;

    LoadTrustStore(options);
    ReturnErrorOnFailure(InitCommissioner(options));

    mWifiSsid     = options.wifiSsid;
    mWifiPassword = options.wifiPassword;
    return mCommissioning.Init(mCommissioner, mStorage, options.defaultFabricLabel);
}

CHIP_ERROR Controller::InitCommissioner(const Options & options)
{
    ReturnErrorOnFailure(mIssuer.Init(mStorage));

    Crypto::P256Keypair operationalKey;
    ReturnErrorOnFailure(operationalKey.Initialize(Crypto::ECPKeyTarget::ECDSA));

    Platform::ScopedMemoryBuffer<uint8_t> rcacBuffer;
    Platform::ScopedMemoryBuffer<uint8_t> nocBuffer;
    VerifyOrReturnError(rcacBuffer.Alloc(Credentials::kMaxDERCertLength), CHIP_ERROR_NO_MEMORY);
    VerifyOrReturnError(nocBuffer.Alloc(Credentials::kMaxDERCertLength), CHIP_ERROR_NO_MEMORY);
    MutableByteSpan rcac(rcacBuffer.Get(), Credentials::kMaxDERCertLength);
    MutableByteSpan noc(nocBuffer.Get(), Credentials::kMaxDERCertLength);
    ReturnErrorOnFailure(mIssuer.IssueControllerNoc(options.fabricId, operationalKey.Pubkey(), rcac, noc));

    auto * verifier = Credentials::GetDefaultDACVerifier(&mTrustStore);
    verifier->EnableCdTestKeySupport(options.enableTestNetDcl);

    chip::Controller::SetupParams params;
    params.operationalCredentialsDelegate = &mIssuer;
    params.deviceAttestationVerifier      = verifier;
    params.operationalKeypair             = &operationalKey;
    params.controllerRCAC                 = rcac;
    params.controllerNOC                  = noc;
    params.controllerVendorId             = static_cast<VendorId>(options.vendorId);
    params.enableServerInteractions       = false;
    ReturnErrorOnFailure(chip::Controller::DeviceControllerFactory::GetInstance().SetupCommissioner(params, mCommissioner));
    mCommissionerInitialized = true;

    FabricIndex fabricIndex = mCommissioner.GetFabricIndex();
    uint8_t compressedFabricId[sizeof(uint64_t)];
    MutableByteSpan compressedFabricIdSpan(compressedFabricId);
    ReturnErrorOnFailure(mCommissioner.GetCompressedFabricIdBytes(compressedFabricIdSpan));
    ReturnErrorOnFailure(
        Credentials::SetSingleIpkEpochKey(&mGroupDataProvider, fabricIndex, mIssuer.Ipk(), compressedFabricIdSpan));

    auto * fabricTable = chip::Controller::DeviceControllerFactory::GetInstance().GetSystemState()->Fabrics();
    ReturnErrorOnFailure(fabricTable->SetFabricLabel(
        fabricIndex, CharSpan(options.defaultFabricLabel.data(), options.defaultFabricLabel.size())));

    Log(LogLevel::kInfo, "Fabric ready: index %u, fabric id 0x" ChipLogFormatX64 ", compressed 0x" ChipLogFormatX64
                         ", controller node 0x" ChipLogFormatX64 ", vendor %u, label \"%s\"",
        fabricIndex, ChipLogValueX64(mCommissioner.GetFabricId()), ChipLogValueX64(mCommissioner.GetCompressedFabricId()),
        ChipLogValueX64(mCommissioner.GetNodeId()), options.vendorId, options.defaultFabricLabel.c_str());
    return CHIP_NO_ERROR;
}

CHIP_ERROR Controller::Commission(const std::string & code, CommissionNetwork network, Commissioning::DoneCallback done)
{
    CommissionRequest request;
    request.code    = code;
    request.network = network;

    if (network == CommissionNetwork::kAuto || network == CommissionNetwork::kWifi)
    {
        request.wifiSsid     = mWifiSsid;
        request.wifiPassword = mWifiPassword;
    }
    if (network == CommissionNetwork::kAuto || network == CommissionNetwork::kThread)
    {
        std::string hexDataset;
        if (ReadOtbrActiveDataset(hexDataset))
        {
            request.threadDataset.resize(hexDataset.size() / 2);
            size_t length = Encoding::HexToBytes(hexDataset.data(), hexDataset.size(), request.threadDataset.data(),
                                                 request.threadDataset.size());
            VerifyOrReturnError(length == request.threadDataset.size() && length > 0, CHIP_ERROR_INVALID_ARGUMENT);
        }
    }

    DeviceLayer::PlatformMgr().LockChipStack();
    CHIP_ERROR err = mCommissioning.Start(std::move(request), std::move(done));
    DeviceLayer::PlatformMgr().UnlockChipStack();
    return err;
}

void Controller::SetNodeListener(NodeListener & listener)
{
    mSubscriptions.Init(mCommissioner, listener);
}

CHIP_ERROR Controller::Subscribe(uint64_t node)
{
    return mSubscriptions.Add(node);
}

CHIP_ERROR Controller::Send(const NodeCommand & command, std::function<void(CHIP_ERROR)> done)
{
    return SendCommand(mCommissioner, command, std::move(done));
}

void Controller::Shutdown()
{
    mSubscriptions.Clear();
    if (mCommissionerInitialized)
    {
        mCommissioner.Shutdown();
        mCommissionerInitialized = false;
    }
    if (mFactoryInitialized)
    {
        chip::Controller::DeviceControllerFactory::GetInstance().Shutdown();
        mFactoryInitialized = false;
    }
    if (mStackInitialized)
    {
        DeviceLayer::PlatformMgr().Shutdown();
        Platform::MemoryShutdown();
        mStackInitialized = false;
    }
}

} // namespace m2m
