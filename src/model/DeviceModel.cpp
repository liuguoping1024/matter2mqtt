#include "DeviceModel.h"

#include "common/Log.h"

#include <algorithm>

namespace m2m {

namespace {

// 需要缓存的属性,与 mqtt_api.md 的 11 个 cluster 对应。全通配订阅收到的其他属性直接丢弃。
bool IsCached(uint32_t cluster, uint32_t attribute)
{
    switch (cluster)
    {
    case ClusterId::kOnOff:
    case ClusterId::kOccupancy:
    case ClusterId::kIlluminance:
    case ClusterId::kTemperature:
    case ClusterId::kHumidity:
    case ClusterId::kBooleanState:
        return attribute == 0;
    case ClusterId::kLevelControl:
        return attribute == 0 || attribute == 2 || attribute == 3; // current, min, max
    case ClusterId::kColorControl:
        return attribute == 0 || attribute == 1 || attribute == 3 || attribute == 4 || attribute == 7 || attribute == 8 ||
            attribute == 0x4000 || attribute == 0x400B || attribute == 0x400C || attribute == kFeatureMapAttribute;
    case ClusterId::kPowerSource:
        return attribute == 12; // BatPercentRemaining
    case ClusterId::kOtaRequestor:
        return attribute == 2 || attribute == 3; // UpdateState, UpdateStateProgress
    case ClusterId::kBasicInformation:
        return attribute == 1 || attribute == 2 || attribute == 3 || attribute == 4 || attribute == 5 || attribute == 9 ||
            attribute == 10 || attribute == 15 || attribute == 18;
    default:
        return false;
    }
}

unsigned long long AsLogId(uint64_t node)
{
    return static_cast<unsigned long long>(node);
}

} // namespace

bool DeviceModel::Init(const std::string & storagePath, uint8_t fabricIndex)
{
    mFabricIndex = fabricIndex;
    return mRegistry.Open(storagePath + "/devices.db") && mRegistry.List(mFabricIndex, mNodes);
}

bool DeviceModel::AddNode(uint64_t node)
{
    if (!mRegistry.Add(mFabricIndex, node))
    {
        return false;
    }
    for (uint64_t known : mNodes)
    {
        if (known == node)
        {
            return true;
        }
    }
    mNodes.push_back(node);
    return true;
}

void DeviceModel::RemoveNode(uint64_t node)
{
    mRegistry.Remove(mFabricIndex, node);
    mNodes.erase(std::remove(mNodes.begin(), mNodes.end(), node), mNodes.end());
    mStates.erase(node);
}

const NodeAttributes & DeviceModel::AttributesOf(uint64_t node) const
{
    static const NodeAttributes kEmpty;
    auto entry = mStates.find(node);
    return entry == mStates.end() ? kEmpty : entry->second.attributes;
}

bool DeviceModel::IsReachable(uint64_t node) const
{
    auto entry = mStates.find(node);
    return entry != mStates.end() && entry->second.reachable;
}

void DeviceModel::OnAttribute(uint64_t node, const AttributePath & path, const AttributeValue & value)
{
    if (!IsCached(path.cluster, path.attribute))
    {
        return;
    }
    NodeState & state = mStates[node];
    auto entry        = state.attributes.find(path);
    if (entry != state.attributes.end() && entry->second == value)
    {
        return;
    }
    state.attributes[path] = value;
    state.changes++;
}

void DeviceModel::OnReportEnd(uint64_t node)
{
    NodeState & state = mStates[node];
    state.lastReport  = time(nullptr);
    if (!state.initialized)
    {
        state.initialized = true;
        Log(LogLevel::kInfo, "node %llu first report: %zu attributes cached", AsLogId(node), state.attributes.size());
    }
    if (state.changes > 0)
    {
        state.changes = 0;
        if (mObserver != nullptr)
        {
            mObserver->OnNodeStateChanged(node);
        }
    }
}

void DeviceModel::OnKeepAlive(uint64_t node)
{
    mStates[node].lastReport = time(nullptr);
}

void DeviceModel::OnReachabilityChanged(uint64_t node, bool reachable)
{
    mStates[node].reachable = reachable;
    Log(LogLevel::kInfo, "node %llu %s", AsLogId(node), reachable ? "online" : "offline");
    if (mObserver != nullptr)
    {
        mObserver->OnNodeAvailabilityChanged(node, reachable);
    }
}

} // namespace m2m
