#include "Commissioning.h"

#include "BleLock.h"
#include "common/Log.h"

#include <app-common/zap-generated/cluster-objects.h>
#include <controller/InvokeInteraction.h>
#include <lib/core/CHIPEncoding.h>
#include <lib/support/Span.h>
#include <platform/CHIPDeviceLayer.h>

using namespace chip;
using namespace chip::Controller;

namespace m2m {

namespace {

constexpr char kNextNodeIdStorageKey[] = "m2m/next-node";
constexpr NodeId kFirstNodeId          = 1;

// M0 里 BLE 配网偶发中途断开,重试即成功。
constexpr unsigned kMaxAttempts            = 3;
constexpr System::Clock::Seconds32 kRetryDelay(3);
// 单次尝试的上限:发现设备阶段 SDK 本身没有总超时。
constexpr System::Clock::Seconds32 kAttemptTimeout(240);

bool IsAttestationStage(CommissioningStage stage)
{
    return stage == CommissioningStage::kAttestationVerification || stage == CommissioningStage::kAttestationRevocationCheck;
}

} // namespace

CHIP_ERROR Commissioning::Init(DeviceCommissioner & commissioner, PersistentStorageDelegate & storage,
                               const std::string & fabricLabel)
{
    mCommissioner = &commissioner;
    mStorage      = &storage;
    mFabricLabel  = fabricLabel;
    mCommissioner->RegisterPairingDelegate(this);
    return CHIP_NO_ERROR;
}

CHIP_ERROR Commissioning::AllocateNodeId(NodeId & nodeId)
{
    uint8_t buffer[sizeof(uint64_t)];
    uint16_t size  = sizeof(buffer);
    CHIP_ERROR err = mStorage->SyncGetKeyValue(kNextNodeIdStorageKey, buffer, size);
    if (err == CHIP_NO_ERROR)
    {
        VerifyOrReturnError(size == sizeof(buffer), CHIP_ERROR_INTEGRITY_CHECK_FAILED);
        nodeId = Encoding::LittleEndian::Get64(buffer);
    }
    else
    {
        VerifyOrReturnError(err == CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND, err);
        nodeId = kFirstNodeId;
    }
    // 先存后用:配网中途断电也不会把同一个 id 发给下一台设备。
    Encoding::LittleEndian::Put64(buffer, nodeId + 1);
    return mStorage->SyncSetKeyValue(kNextNodeIdStorageKey, buffer, sizeof(buffer));
}

CHIP_ERROR Commissioning::Start(CommissionRequest request, std::vector<uint8_t> threadDataset, DoneCallback done)
{
    VerifyOrReturnError(mCommissioner != nullptr, CHIP_ERROR_INCORRECT_STATE);
    VerifyOrReturnError(!mBusy, CHIP_ERROR_BUSY);
    VerifyOrReturnError(!request.code.empty(), CHIP_ERROR_INVALID_ARGUMENT);
    VerifyOrReturnError(request.network != CommissionNetwork::kWifi || !request.wifiSsid.empty(), CHIP_ERROR_INVALID_ARGUMENT);
    VerifyOrReturnError(request.network != CommissionNetwork::kThread || !threadDataset.empty(),
                        CHIP_ERROR_INVALID_ARGUMENT);

    NodeId nodeId;
    ReturnErrorOnFailure(AllocateNodeId(nodeId));

    mHoldsBle = request.network != CommissionNetwork::kNetworkOnly;
    if (mHoldsBle && !AcquireBle())
    {
        mHoldsBle = false;
        return CHIP_ERROR_BUSY;
    }

    mBusy      = true;
    mRetryable = true;
    mAttempt   = 0;
    mNodeId    = nodeId;
    mRequest   = std::move(request);
    mThreadDataset = std::move(threadDataset);
    mDone      = std::move(done);

    CHIP_ERROR err = StartAttempt();
    if (err != CHIP_NO_ERROR)
    {
        mDone = nullptr;
        Finish(err);
    }
    return err;
}

CHIP_ERROR Commissioning::StartAttempt()
{
    mAttempt++;
    Log(LogLevel::kInfo, "commissioning node %llu, attempt %u/%u", static_cast<unsigned long long>(mNodeId), mAttempt, kMaxAttempts);

    CommissioningParameters params;
    if (mRequest.network == CommissionNetwork::kAuto || mRequest.network == CommissionNetwork::kWifi)
    {
        if (!mRequest.wifiSsid.empty())
        {
            params.SetWiFiCredentials(WiFiCredentials(ByteSpan(Uint8::from_const_char(mRequest.wifiSsid.data()), mRequest.wifiSsid.size()),
                                                      ByteSpan(Uint8::from_const_char(mRequest.wifiPassword.data()),
                                                               mRequest.wifiPassword.size())));
        }
    }
    if (mRequest.network == CommissionNetwork::kAuto || mRequest.network == CommissionNetwork::kThread)
    {
        if (!mThreadDataset.empty())
        {
            params.SetThreadOperationalDataset(ByteSpan(mThreadDataset.data(), mThreadDataset.size()));
        }
    }

    const DiscoveryType discovery =
        mRequest.network == CommissionNetwork::kNetworkOnly ? DiscoveryType::kDiscoveryNetworkOnly : DiscoveryType::kAll;

    ReturnErrorOnFailure(DeviceLayer::SystemLayer().StartTimer(kAttemptTimeout, HandleTimeout, this));
    return mCommissioner->PairDevice(mNodeId, mRequest.code.c_str(), params, discovery);
}

void Commissioning::OnPairingComplete(CHIP_ERROR error)
{
    // 配对码错误或找不到设备。连续尝试错误的配对码会让设备锁定,不重试。
    if (mBusy && error != CHIP_NO_ERROR)
    {
        Log(LogLevel::kError, "pairing failed: %s", error.AsString());
        Finish(error);
    }
}

void Commissioning::OnCommissioningFailure(PeerId peerId, CHIP_ERROR error, CommissioningStage stageFailed,
                                           Optional<Credentials::AttestationVerificationResult> additionalErrorInfo)
{
    Log(LogLevel::kWarning, "commissioning failed at %s: %s", StageToString(stageFailed), error.AsString());
    // 证书校验失败是设备或信任库的问题,重试没有意义。
    if (IsAttestationStage(stageFailed))
    {
        mRetryable = false;
    }
}

void Commissioning::OnCommissioningComplete(NodeId nodeId, CHIP_ERROR error)
{
    if (!mBusy || nodeId != mNodeId)
    {
        return;
    }
    DeviceLayer::SystemLayer().CancelTimer(HandleTimeout, this);

    if (error == CHIP_NO_ERROR)
    {
        WriteFabricLabel();
    }
    else if (mRetryable && mAttempt < kMaxAttempts)
    {
        ScheduleRetry();
    }
    else
    {
        Finish(error);
    }
}

void Commissioning::ScheduleRetry()
{
    CHIP_ERROR err = DeviceLayer::SystemLayer().StartTimer(kRetryDelay, HandleRetryTimer, this);
    if (err != CHIP_NO_ERROR)
    {
        Finish(err);
    }
}

void Commissioning::HandleRetryTimer(System::Layer *, void * context)
{
    auto * self    = static_cast<Commissioning *>(context);
    CHIP_ERROR err = self->StartAttempt();
    if (err != CHIP_NO_ERROR)
    {
        self->Finish(err);
    }
}

void Commissioning::HandleTimeout(System::Layer *, void * context)
{
    auto * self = static_cast<Commissioning *>(context);
    Log(LogLevel::kError, "commissioning node %llu timed out", static_cast<unsigned long long>(self->mNodeId));
    NodeId nodeId = self->mNodeId;
    self->Finish(CHIP_ERROR_TIMEOUT);
    // Finish 之后 mBusy 已清,StopPairing 触发的回调会被忽略。
    CHIP_ERROR err = self->mCommissioner->StopPairing(nodeId);
    if (err != CHIP_NO_ERROR)
    {
        Log(LogLevel::kWarning, "StopPairing: %s", err.AsString());
    }
}

// CHIP 的配网流程不写 Fabric 标签,要在配网完成后单独发。失败不影响配网结果。
void Commissioning::WriteFabricLabel()
{
    CHIP_ERROR err = mCommissioner->GetConnectedDevice(mNodeId, &mOnConnected, &mOnConnectionFailure);
    if (err != CHIP_NO_ERROR)
    {
        Log(LogLevel::kWarning, "cannot connect to node to set Fabric label: %s", err.AsString());
        Finish(CHIP_NO_ERROR);
    }
}

void Commissioning::HandleConnected(void * context, Messaging::ExchangeManager & exchangeManager, const SessionHandle & session)
{
    auto * self = static_cast<Commissioning *>(context);

    app::Clusters::OperationalCredentials::Commands::UpdateFabricLabel::Type request;
    request.label = CharSpan(self->mFabricLabel.data(), self->mFabricLabel.size());

    auto onSuccess = [self](const app::ConcreteCommandPath &, const app::StatusIB &, const auto &) {
        Log(LogLevel::kInfo, "Fabric label set on node %llu", static_cast<unsigned long long>(self->mNodeId));
        self->Finish(CHIP_NO_ERROR);
    };
    auto onFailure = [self](CHIP_ERROR error) {
        Log(LogLevel::kWarning, "cannot set Fabric label on node %llu: %s", static_cast<unsigned long long>(self->mNodeId),
            error.AsString());
        self->Finish(CHIP_NO_ERROR);
    };

    CHIP_ERROR err = InvokeCommandRequest(&exchangeManager, session, kRootEndpointId, request, onSuccess, onFailure);
    if (err != CHIP_NO_ERROR)
    {
        onFailure(err);
    }
}

void Commissioning::HandleConnectionFailure(void * context, const ScopedNodeId &, CHIP_ERROR error)
{
    auto * self = static_cast<Commissioning *>(context);
    Log(LogLevel::kWarning, "cannot connect to node to set Fabric label: %s", error.AsString());
    self->Finish(CHIP_NO_ERROR);
}

void Commissioning::Finish(CHIP_ERROR error)
{
    DeviceLayer::SystemLayer().CancelTimer(HandleTimeout, this);
    DeviceLayer::SystemLayer().CancelTimer(HandleRetryTimer, this);

    if (mHoldsBle)
    {
        ReleaseBle();
        mHoldsBle = false;
    }
    mBusy = false;

    // 不保留凭据副本。
    mRequest = CommissionRequest();
    mThreadDataset.clear();

    if (error == CHIP_NO_ERROR)
    {
        Log(LogLevel::kInfo, "commissioned node %llu", static_cast<unsigned long long>(mNodeId));
    }
    else
    {
        Log(LogLevel::kError, "commissioning node %llu failed: %s", static_cast<unsigned long long>(mNodeId), error.AsString());
    }

    if (mDone)
    {
        DoneCallback done = std::move(mDone);
        mDone             = nullptr;
        done(error, mNodeId);
    }
}

} // namespace m2m
