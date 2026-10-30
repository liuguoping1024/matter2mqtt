#include "Subscriptions.h"

#include "common/Log.h"

#include <algorithm>
#include <app/InteractionModelEngine.h>
#include <app/ReadPrepareParams.h>
#include <lib/core/TLV.h>
#include <lib/support/CodeUtils.h>
#include <platform/CHIPDeviceLayer.h>

using namespace chip;
using namespace chip::app;

namespace m2m {

namespace {

constexpr uint16_t kMinIntervalFloorSeconds   = 1;
constexpr uint16_t kMaxIntervalCeilingSeconds = 60;

// SDK 默认的退避上限是 92 分钟,设备断电恢复后要等太久。
constexpr uint32_t kMaxResubscribeWaitMs = 60 * 1000;
// 订阅断开后的宽限期,期满还没恢复才判为不可达(matter.js 的做法,它用 3 分钟)。
// 不按失败次数算:设备不通时一次 CASE 超时就要 80 秒。
constexpr System::Clock::Seconds32 kOfflineGracePeriod(60);
constexpr System::Clock::Seconds32 kRestartDelay(60);

unsigned long long AsLogId(NodeId node)
{
    return static_cast<unsigned long long>(node);
}

bool DecodeScalar(TLV::TLVReader & reader, AttributeValue & value)
{
    switch (reader.GetType())
    {
    case TLV::kTLVType_Boolean: {
        bool decoded;
        VerifyOrReturnValue(reader.Get(decoded) == CHIP_NO_ERROR, false);
        value = decoded;
        return true;
    }
    case TLV::kTLVType_SignedInteger: {
        int64_t decoded;
        VerifyOrReturnValue(reader.Get(decoded) == CHIP_NO_ERROR, false);
        value = decoded;
        return true;
    }
    case TLV::kTLVType_UnsignedInteger: {
        uint64_t decoded;
        VerifyOrReturnValue(reader.Get(decoded) == CHIP_NO_ERROR, false);
        value = decoded;
        return true;
    }
    case TLV::kTLVType_FloatingPointNumber: {
        double decoded;
        VerifyOrReturnValue(reader.Get(decoded) == CHIP_NO_ERROR, false);
        value = decoded;
        return true;
    }
    case TLV::kTLVType_UTF8String: {
        CharSpan decoded;
        VerifyOrReturnValue(reader.Get(decoded) == CHIP_NO_ERROR, false);
        value = std::string(decoded.data(), decoded.size());
        return true;
    }
    case TLV::kTLVType_Null:
        value = std::monostate();
        return true;
    default:
        return false; // 列表、结构体
    }
}

} // namespace

NodeSubscription::NodeSubscription(Controller::DeviceCommissioner & commissioner, NodeListener & listener, NodeId node) :
    mCommissioner(commissioner), mListener(listener), mNode(node)
{}

NodeSubscription::~NodeSubscription()
{
    DeviceLayer::SystemLayer().CancelTimer(HandleRestartTimer, this);
    DeviceLayer::SystemLayer().CancelTimer(HandleGraceTimer, this);
}

CHIP_ERROR NodeSubscription::Start()
{
    // 只订阅一条全通配路径:规范只保证每个订阅 3 条路径,超过时设备可能拒绝。
    // python-matter-server 与 matter.js 也是这样。不需要的属性在上层丢弃。
    ReadPrepareParams params;
    params.mpAttributePathParamsList    = &mPath;
    params.mAttributePathParamsListSize = 1;
    params.mMinIntervalFloorSeconds     = kMinIntervalFloorSeconds;
    params.mMaxIntervalCeilingSeconds   = kMaxIntervalCeilingSeconds;
    params.mKeepSubscriptions           = false;

    mClient = std::make_unique<ReadClient>(InteractionModelEngine::GetInstance(), mCommissioner.ExchangeMgr(), *this,
                                           ReadClient::InteractionType::Subscribe);
    return mClient->SendAutoResubscribeRequest(ScopedNodeId(mNode, mCommissioner.GetFabricIndex()), std::move(params));
}

void NodeSubscription::OnAttributeData(const ConcreteDataAttributePath & path, TLV::TLVReader * data, const StatusIB & status)
{
    if (data == nullptr || !status.IsSuccess() || path.IsListOperation())
    {
        return;
    }
    AttributeValue value;
    if (DecodeScalar(*data, value))
    {
        mListener.OnAttribute(mNode, AttributePath{ path.mEndpointId, path.mClusterId, path.mAttributeId }, value);
    }
}

void NodeSubscription::OnReportEnd()
{
    mListener.OnReportEnd(mNode);
}

void NodeSubscription::NotifySubscriptionStillActive(const ReadClient &)
{
    mListener.OnKeepAlive(mNode);
}

void NodeSubscription::OnSubscriptionEstablished(SubscriptionId)
{
    uint16_t floorSeconds   = 0;
    uint16_t ceilingSeconds = 0;
    CHIP_ERROR err          = mClient->GetReportingIntervals(floorSeconds, ceilingSeconds);
    if (err == CHIP_NO_ERROR)
    {
        Log(LogLevel::kInfo, "node %llu subscribed, report interval %u-%u s", AsLogId(mNode), floorSeconds, ceilingSeconds);
    }
    mFailures = 0;
    DeviceLayer::SystemLayer().CancelTimer(HandleGraceTimer, this);
    SetReachable(true);
}

CHIP_ERROR NodeSubscription::OnResubscriptionNeeded(ReadClient * client, CHIP_ERROR terminationCause)
{
    mFailures++;
    const uint32_t waitMs = std::min(client->ComputeTimeTillNextSubscription(), kMaxResubscribeWaitMs);
    Log(LogLevel::kInfo, "node %llu subscription lost (%s), attempt %u, retrying in %u ms", AsLogId(mNode),
        terminationCause.AsString(), mFailures, waitMs);
    if (!mReported)
    {
        // 启动后一次都没连上,没有「短暂断开」可言,直接报不可达,上层不要继续显示旧状态。
        SetReachable(false);
    }
    else if (mReachable && !DeviceLayer::SystemLayer().IsTimerActive(HandleGraceTimer, this))
    {
        CHIP_ERROR err = DeviceLayer::SystemLayer().StartTimer(kOfflineGracePeriod, HandleGraceTimer, this);
        if (err != CHIP_NO_ERROR)
        {
            SetReachable(false);
        }
    }
    return client->ScheduleResubscription(waitMs, NullOptional, true);
}

void NodeSubscription::OnError(CHIP_ERROR error)
{
    Log(LogLevel::kWarning, "node %llu subscription error: %s", AsLogId(mNode), error.AsString());
}

void NodeSubscription::OnDone(ReadClient *)
{
    // 正常情况下自动重订阅不会走到这里;走到了就过一会儿重新开始。
    Log(LogLevel::kWarning, "node %llu subscription ended, restarting in %u s", AsLogId(mNode), kRestartDelay.count());
    mClient.reset();
    DeviceLayer::SystemLayer().CancelTimer(HandleGraceTimer, this);
    SetReachable(false);
    CHIP_ERROR err = DeviceLayer::SystemLayer().StartTimer(kRestartDelay, HandleRestartTimer, this);
    if (err != CHIP_NO_ERROR)
    {
        Log(LogLevel::kError, "cannot schedule subscription restart for node %llu: %s", AsLogId(mNode), err.AsString());
    }
}

void NodeSubscription::HandleRestartTimer(System::Layer *, void * context)
{
    auto * self    = static_cast<NodeSubscription *>(context);
    CHIP_ERROR err = self->Start();
    if (err != CHIP_NO_ERROR)
    {
        Log(LogLevel::kError, "cannot restart subscription for node %llu: %s", AsLogId(self->mNode), err.AsString());
    }
}

void NodeSubscription::HandleGraceTimer(System::Layer *, void * context)
{
    static_cast<NodeSubscription *>(context)->SetReachable(false);
}

void NodeSubscription::SetReachable(bool reachable)
{
    if (!mReported || mReachable != reachable)
    {
        mReported  = true;
        mReachable = reachable;
        mListener.OnReachabilityChanged(mNode, reachable);
    }
}

void Subscriptions::Init(Controller::DeviceCommissioner & commissioner, NodeListener & listener)
{
    mCommissioner = &commissioner;
    mListener     = &listener;
}

CHIP_ERROR Subscriptions::Add(NodeId node)
{
    VerifyOrReturnError(mCommissioner != nullptr && mListener != nullptr, CHIP_ERROR_INCORRECT_STATE);
    auto subscription = std::make_unique<NodeSubscription>(*mCommissioner, *mListener, node);
    ReturnErrorOnFailure(subscription->Start());
    mNodes[node] = std::move(subscription);
    return CHIP_NO_ERROR;
}

void Subscriptions::Remove(NodeId node)
{
    mNodes.erase(node);
}

void Subscriptions::Clear()
{
    mNodes.clear();
}

} // namespace m2m
