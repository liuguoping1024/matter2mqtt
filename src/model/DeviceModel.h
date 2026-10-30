#pragma once

#include "DeviceState.h"
#include "NodeRegistry.h"
#include "matter/NodeEvents.h"

#include <ctime>
#include <map>
#include <string>
#include <vector>

namespace m2m {

// 设备状态有变化时通知上层。都在 Matter 线程。
class ModelObserver
{
public:
    virtual ~ModelObserver() = default;
    virtual void OnNodeStateChanged(uint64_t node) = 0;
    virtual void OnNodeAvailabilityChanged(uint64_t node, bool available) = 0;
};

// 设备清单 + 状态缓存。状态只在内存。除 Init 外都在 Matter 线程(或持 LockChipStack)调用。
class DeviceModel : public NodeListener
{
public:
    bool Init(const std::string & storagePath, uint8_t fabricIndex);

    void SetObserver(ModelObserver * observer) { mObserver = observer; }

    bool AddNode(uint64_t node);
    void RemoveNode(uint64_t node);
    const std::vector<uint64_t> & Nodes() const { return mNodes; }

    const NodeAttributes & AttributesOf(uint64_t node) const;
    bool IsReachable(uint64_t node) const;

    std::string GetSetting(const std::string & key) const { return mRegistry.GetSetting(key); }
    void SetSetting(const std::string & key, const std::string & value) { mRegistry.SetSetting(key, value); }

    // NodeListener
    void OnAttribute(uint64_t node, const AttributePath & path, const AttributeValue & value) override;
    void OnReportEnd(uint64_t node) override;
    void OnKeepAlive(uint64_t node) override;
    void OnReachabilityChanged(uint64_t node, bool reachable) override;

private:
    struct NodeState
    {
        NodeAttributes attributes;
        bool reachable   = false;
        bool initialized = false;   // 第一次完整报告已收到
        unsigned changes = 0;       // 本次报告里变化的属性数
        time_t lastReport = 0;
    };

    NodeRegistry mRegistry;
    uint8_t mFabricIndex     = 0;
    ModelObserver * mObserver = nullptr;
    std::vector<uint64_t> mNodes;
    std::map<uint64_t, NodeState> mStates;
};

} // namespace m2m
