#pragma once

#include "NodeRegistry.h"
#include "matter/NodeEvents.h"

#include <ctime>
#include <map>
#include <string>
#include <vector>

namespace m2m {

// 设备清单 + 状态缓存。状态只在内存。除 Init 外都在 Matter 线程(或持 LockChipStack)调用。
class DeviceModel : public NodeListener
{
public:
    bool Init(const std::string & storagePath, uint8_t fabricIndex);

    bool AddNode(uint64_t node);
    const std::vector<uint64_t> & Nodes() const { return mNodes; }

    // 把一个节点的缓存打到日志,开发用。
    void LogNodeState(uint64_t node) const;

    // NodeListener
    void OnAttribute(uint64_t node, const AttributePath & path, const AttributeValue & value) override;
    void OnReportEnd(uint64_t node) override;
    void OnReachabilityChanged(uint64_t node, bool reachable) override;

private:
    struct NodeState
    {
        std::map<AttributePath, AttributeValue> attributes;
        bool reachable   = false;
        bool initialized = false;   // 第一次完整报告已收到
        unsigned changes = 0;       // 本次报告里变化的属性数
        time_t lastReport = 0;
    };

    NodeRegistry mRegistry;
    uint8_t mFabricIndex = 0;
    std::vector<uint64_t> mNodes;
    std::map<uint64_t, NodeState> mStates;
};

} // namespace m2m
