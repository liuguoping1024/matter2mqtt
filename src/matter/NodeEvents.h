#pragma once

#include <cstdint>
#include <string>
#include <tuple>
#include <variant>

namespace m2m {

// 这个头文件不依赖 CHIP,上层(model、mqtt)通过它接收设备数据。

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
    virtual void OnReachabilityChanged(uint64_t node, bool reachable) = 0;
};

} // namespace m2m
