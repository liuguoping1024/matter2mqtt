#include "DeviceModel.h"

#include "common/Log.h"

namespace m2m {

namespace {

constexpr uint32_t kBasicInformation = 0x0028;
constexpr uint32_t kOtaRequestor     = 0x002A;
constexpr uint32_t kPowerSource      = 0x002F;
constexpr uint32_t kBooleanState     = 0x0045;
constexpr uint32_t kOnOff            = 0x0006;
constexpr uint32_t kLevelControl     = 0x0008;
constexpr uint32_t kColorControl     = 0x0300;
constexpr uint32_t kIlluminance      = 0x0400;
constexpr uint32_t kTemperature      = 0x0402;
constexpr uint32_t kHumidity         = 0x0405;
constexpr uint32_t kOccupancy        = 0x0406;
constexpr uint32_t kFeatureMap       = 0xFFFC;

// 需要缓存的属性,与 mqtt_api.md 的 11 个 cluster 对应。全通配订阅收到的其他属性直接丢弃。
bool IsCached(uint32_t cluster, uint32_t attribute)
{
    switch (cluster)
    {
    case kOnOff:
    case kOccupancy:
    case kIlluminance:
    case kTemperature:
    case kHumidity:
    case kBooleanState:
        return attribute == 0;
    case kLevelControl:
        return attribute == 0 || attribute == 2 || attribute == 3; // current, min, max
    case kColorControl:
        return attribute == 0 || attribute == 1 || attribute == 3 || attribute == 4 || attribute == 7 || attribute == 8 ||
            attribute == 0x4000 || attribute == 0x400B || attribute == 0x400C || attribute == kFeatureMap;
    case kPowerSource:
        return attribute == 12; // BatPercentRemaining
    case kOtaRequestor:
        return attribute == 2 || attribute == 3; // UpdateState, UpdateStateProgress
    case kBasicInformation:
        return attribute == 1 || attribute == 2 || attribute == 3 || attribute == 4 || attribute == 5 || attribute == 9 ||
            attribute == 10 || attribute == 15 || attribute == 18;
    default:
        return false;
    }
}

std::string ToLogString(const AttributeValue & value)
{
    if (std::holds_alternative<bool>(value))
    {
        return std::get<bool>(value) ? "true" : "false";
    }
    if (std::holds_alternative<int64_t>(value))
    {
        return std::to_string(std::get<int64_t>(value));
    }
    if (std::holds_alternative<uint64_t>(value))
    {
        return std::to_string(std::get<uint64_t>(value));
    }
    if (std::holds_alternative<double>(value))
    {
        return std::to_string(std::get<double>(value));
    }
    if (std::holds_alternative<std::string>(value))
    {
        return "\"" + std::get<std::string>(value) + "\"";
    }
    return "null";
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
    if (state.initialized)
    {
        Log(LogLevel::kInfo, "node %llu ep%u 0x%04X/0x%04X = %s", AsLogId(node), path.endpoint,
            static_cast<unsigned>(path.cluster), static_cast<unsigned>(path.attribute), ToLogString(value).c_str());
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
    // 第 4 步:changes > 0 时才发布 MQTT。Wi-Fi 灯每 2 s 一次的空报告到这里 changes 为 0。
    state.changes = 0;
}

void DeviceModel::OnReachabilityChanged(uint64_t node, bool reachable)
{
    mStates[node].reachable = reachable;
    Log(LogLevel::kInfo, "node %llu %s", AsLogId(node), reachable ? "online" : "offline");
}

void DeviceModel::LogNodeState(uint64_t node) const
{
    auto entry = mStates.find(node);
    if (entry == mStates.end())
    {
        Log(LogLevel::kInfo, "node %llu: no state", AsLogId(node));
        return;
    }
    const NodeState & state = entry->second;
    Log(LogLevel::kInfo, "node %llu: %s, last report %lld s ago", AsLogId(node), state.reachable ? "online" : "offline",
        static_cast<long long>(time(nullptr) - state.lastReport));
    for (const auto & attribute : state.attributes)
    {
        Log(LogLevel::kInfo, "  ep%u 0x%04X/0x%04X = %s", attribute.first.endpoint, static_cast<unsigned>(attribute.first.cluster),
            static_cast<unsigned>(attribute.first.attribute), ToLogString(attribute.second).c_str());
    }
}

} // namespace m2m
