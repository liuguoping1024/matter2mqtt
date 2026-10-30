#include "Controller.h"

#include "OtbrClient.h"
#include "StoragePaths.h"
#include "common/Log.h"

#include <app-common/zap-generated/cluster-objects.h>
#include <controller/CHIPDeviceControllerFactory.h>
#include <controller/CommissioningWindowOpener.h>
#include <controller/CurrentFabricRemover.h>
#include <controller/WriteInteraction.h>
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
#include <setup_payload/ManualSetupPayloadGenerator.h>
#include <setup_payload/QRCodeSetupPayloadGenerator.h>

#include <thread>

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

std::string ErrorText(CHIP_ERROR error)
{
    return error == CHIP_NO_ERROR ? std::string() : std::string(error.AsString());
}

constexpr uint16_t kShareWindowSeconds     = 900;
constexpr uint32_t kShareWindowIterations = 1000;

struct FabricRemoval
{
    FabricRemoval(chip::Controller::DeviceCommissioner & commissioner, ResultCallback resultCallback) :
        remover(&commissioner), done(std::move(resultCallback)), callback(Handle, this)
    {}

    static void Handle(void * context, NodeId, CHIP_ERROR status)
    {
        auto * self = static_cast<FabricRemoval *>(context);
        self->done(ErrorText(status));
        delete self;
    }

    chip::Controller::CurrentFabricRemover remover;
    ResultCallback done;
    Callback::Callback<chip::Controller::OnCurrentFabricRemove> callback;
};

struct WindowOpening
{
    using Done = std::function<void(const std::string &, const std::string &, const std::string &)>;

    WindowOpening(chip::Controller::DeviceCommissioner & commissioner, Done doneCallback) :
        opener(&commissioner), done(std::move(doneCallback)), callback(Handle, this)
    {}

    static void Handle(void * context, NodeId, CHIP_ERROR status, SetupPayload setupPayload)
    {
        auto * self = static_cast<WindowOpening *>(context);
        std::string manualCode;
        std::string qrCode;
        if (status == CHIP_NO_ERROR)
        {
            status = ManualSetupPayloadGenerator(setupPayload).payloadDecimalStringRepresentation(manualCode);
        }
        if (status == CHIP_NO_ERROR)
        {
            status = QRCodeSetupPayloadGenerator(setupPayload).payloadBase38Representation(qrCode);
        }
        self->done(ErrorText(status), manualCode, qrCode);
        delete self;
    }

    chip::Controller::CommissioningWindowOpener opener;
    Done done;
    SetupPayload payload;
    Callback::Callback<chip::Controller::OnOpenCommissioningWindow> callback;
};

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

void Controller::SetNodeListener(NodeListener & listener)
{
    mSubscriptions.Init(mCommissioner, listener);
}

void Controller::SendCommand(const NodeCommand & command, ResultCallback done)
{
    CHIP_ERROR err = m2m::SendCommand(mCommissioner, command, [done](CHIP_ERROR error) { done(ErrorText(error)); });
    if (err != CHIP_NO_ERROR)
    {
        done(ErrorText(err));
    }
}

void Controller::Commission(CommissionRequest request, std::function<void(const std::string & error, uint64_t node)> done)
{
    // 读 OTBR 可能阻塞几秒,不能在 Matter 线程做。
    std::thread([this, request = std::move(request), done = std::move(done)]() mutable {
        std::vector<uint8_t> dataset;
        if (request.network == CommissionNetwork::kAuto || request.network == CommissionNetwork::kThread)
        {
            std::string hex = std::move(request.threadDatasetHex);
            if (hex.empty())
            {
                ReadOtbrActiveDataset(hex);
            }
            dataset.resize(hex.size() / 2);
            const size_t length = Encoding::HexToBytes(hex.data(), hex.size(), dataset.data(), dataset.size());
            if (length != dataset.size() || (hex.size() % 2) != 0)
            {
                Log(LogLevel::kWarning, "ignoring malformed Thread dataset");
                dataset.clear();
            }
        }

        DeviceLayer::PlatformMgr().LockChipStack();
        if (request.network == CommissionNetwork::kThread && dataset.empty())
        {
            done("no Thread dataset stored; set it first", 0);
        }
        else
        {
            CHIP_ERROR err = mCommissioning.Start(std::move(request), std::move(dataset),
                                                  [done](CHIP_ERROR error, NodeId node) { done(ErrorText(error), node); });
            if (err != CHIP_NO_ERROR)
            {
                done(ErrorText(err), 0);
            }
        }
        DeviceLayer::PlatformMgr().UnlockChipStack();
    }).detach();
}

void Controller::Subscribe(uint64_t node)
{
    CHIP_ERROR err = mSubscriptions.Add(node);
    if (err != CHIP_NO_ERROR)
    {
        Log(LogLevel::kError, "cannot subscribe to node %llu: %s", static_cast<unsigned long long>(node), err.AsString());
    }
}

void Controller::RemoveNode(uint64_t node, bool tryDevice, ResultCallback done)
{
    mSubscriptions.Remove(node);
    if (!tryDevice)
    {
        done("");
        return;
    }
    // 只把本程序的 Fabric 从设备上移除,设备上其他管理员不受影响。
    auto * context = new FabricRemoval(mCommissioner, std::move(done));
    CHIP_ERROR err = context->remover.RemoveCurrentFabric(node, &context->callback);
    if (err != CHIP_NO_ERROR)
    {
        context->done(ErrorText(err));
        delete context;
    }
}

void Controller::Interview(uint64_t node, ResultCallback done)
{
    // 重新建立订阅,设备会发一次完整报告。
    mSubscriptions.Remove(node);
    CHIP_ERROR err = mSubscriptions.Add(node);
    done(ErrorText(err));
}

void Controller::WriteNodeLabel(uint64_t node, const std::string & name, ResultCallback done)
{
    CHIP_ERROR err = WithConnectedDevice(
        mCommissioner, node,
        [name, done](Messaging::ExchangeManager &, const SessionHandle & session) {
            using NodeLabel = app::Clusters::BasicInformation::Attributes::NodeLabel::TypeInfo;
            CHIP_ERROR writeError = chip::Controller::WriteAttribute<NodeLabel>(
                session, kRootEndpointId, CharSpan(name.data(), name.size()),
                [done](const app::ConcreteAttributePath &) { done(""); },
                [done](const app::ConcreteAttributePath *, CHIP_ERROR error) { done(ErrorText(error)); });
            if (writeError != CHIP_NO_ERROR)
            {
                done(ErrorText(writeError));
            }
        },
        [done](CHIP_ERROR error) { done(ErrorText(error)); });
    if (err != CHIP_NO_ERROR)
    {
        done(ErrorText(err));
    }
}

void Controller::OpenCommissioningWindow(
    uint64_t node, std::function<void(const std::string & error, const std::string & manualCode, const std::string & qrCode)> done)
{
    uint16_t discriminator = 0;
    CHIP_ERROR err         = Crypto::DRBG_get_bytes(reinterpret_cast<uint8_t *>(&discriminator), sizeof(discriminator));
    if (err != CHIP_NO_ERROR)
    {
        done(ErrorText(err), "", "");
        return;
    }
    discriminator &= 0x0FFF;

    auto * context = new WindowOpening(mCommissioner, std::move(done));
    err            = context->opener.OpenCommissioningWindow(chip::Controller::CommissioningWindowPasscodeParams()
                                                      .SetNodeId(node)
                                                      .SetTimeout(kShareWindowSeconds)
                                                      .SetIteration(kShareWindowIterations)
                                                      .SetDiscriminator(discriminator)
                                                      .SetSetupPIN(NullOptional)
                                                      .SetSalt(NullOptional)
                                                      .SetReadVIDPIDAttributes(true)
                                                      .SetCallback(&context->callback),
                                                  context->payload);
    if (err != CHIP_NO_ERROR)
    {
        context->done(ErrorText(err), "", "");
        delete context;
    }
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
