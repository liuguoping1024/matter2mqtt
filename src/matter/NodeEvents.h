#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <tuple>
#include <variant>
#include <vector>

namespace m2m {

// 这个头文件不依赖 CHIP,上层(model、mqtt)通过它和 Matter 层交互。

struct AttributePath
{
    uint16_t endpoint;
    uint32_t cluster;
    uint32_t attribute;

    bool operator<(const AttributePath & other) const
    {
        return std::tie(endpoint, cluster, attribute) < std::tie(other.endpoint, other.cluster, other.attribute);
    }
};

// monostate 表示 Matter 的 null。列表和结构体属性不解码。
using AttributeValue = std::variant<std::monostate, bool, int64_t, uint64_t, double, std::string>;

// 回调都在 Matter 线程。
class NodeListener
{
public:
    virtual ~NodeListener() = default;

    virtual void OnAttribute(uint64_t node, const AttributePath & path, const AttributeValue & value) = 0;
    // 一次报告结束,同一次报告里的属性变化应合并处理。
    virtual void OnReportEnd(uint64_t node) = 0;
    // 设备发来没有数据的心跳,说明订阅还活着。
    virtual void OnKeepAlive(uint64_t node) = 0;
    virtual void OnReachabilityChanged(uint64_t node, bool reachable) = 0;
};

struct NodeCommand
{
    enum class Type
    {
        kOn,
        kOff,
        kToggle,
        kMoveToLevel,                   // a = level
        kMoveToLevelWithOnOff,          // a = level
        kMove,                          // a = moveMode, b = rate
        kMoveWithOnOff,                 // a = moveMode, b = rate
        kStep,                          // a = stepMode, b = stepSize
        kStepWithOnOff,                 // a = stepMode, b = stepSize
        kLevelStop,                     //
        kMoveToColorTemperature,        // a = mireds
        kMoveToHueAndSaturation,        // a = hue, b = saturation
        kEnhancedMoveToHueAndSaturation, // a = enhancedHue, b = saturation
        kMoveToHue,                     // a = hue, b = direction
        kEnhancedMoveToHue,             // a = enhancedHue, b = direction
        kMoveToSaturation,              // a = saturation
        kMoveToColor,                   // a = x, b = y
        kMoveHue,                       // a = moveMode, b = rate
        kStepHue,                       // a = stepMode, b = stepSize
        kMoveSaturation,                // a = moveMode, b = rate
        kStepSaturation,                // a = stepMode, b = stepSize
        kMoveColorTemperature,          // a = moveMode, b = rate, c = minMireds, d = maxMireds
        kStepColorTemperature,          // a = stepMode, b = stepSize, c = minMireds, d = maxMireds
    };

    Type type;
    uint64_t node           = 0;
    uint16_t endpoint       = 0;
    uint16_t a              = 0;
    uint16_t b              = 0;
    uint16_t c              = 0;
    uint16_t d              = 0;
    uint16_t transitionTime = 0; // 单位 0.1 s
};

enum class CommissionNetwork
{
    kAuto,        // 提供所有已有凭据,由设备支持的网络决定
    kWifi,        // 只提供 Wi-Fi 凭据
    kThread,      // 只提供 Thread dataset
    kNetworkOnly, // 设备已在网络上(如多管理员),不用 BLE,不提供凭据
};

struct CommissionRequest
{
    std::string code;
    CommissionNetwork network = CommissionNetwork::kAuto;
    std::string wifiSsid;
    std::string wifiPassword;
    std::string threadDatasetHex; // 空时从本机 OTBR 读
};

// 空字符串表示成功。
using ResultCallback = std::function<void(const std::string & error)>;

// 除特别说明外,方法和回调都在 Matter 线程。
class ControllerApi
{
public:
    virtual ~ControllerApi() = default;

    virtual void SendCommand(const NodeCommand & command, ResultCallback done) = 0;
    virtual void Commission(CommissionRequest request, std::function<void(const std::string & error, uint64_t node)> done) = 0;
    virtual void Subscribe(uint64_t node) = 0;
    // tryDevice 为 false 时只清本地,不去连设备(设备离线时一次 CASE 超时要 80 秒)。
    virtual void RemoveNode(uint64_t node, bool tryDevice, ResultCallback done) = 0;
    virtual void Interview(uint64_t node, ResultCallback done) = 0;
    virtual void WriteNodeLabel(uint64_t node, const std::string & name, ResultCallback done) = 0;
    virtual void OpenCommissioningWindow(
        uint64_t node, std::function<void(const std::string & error, const std::string & manualCode, const std::string & qrCode)> done) = 0;
};

} // namespace m2m
