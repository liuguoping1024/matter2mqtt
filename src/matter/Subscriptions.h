#pragma once

#include "NodeEvents.h"

#include <app/AttributePathParams.h>
#include <app/ReadClient.h>
#include <controller/CHIPDeviceController.h>

#include <map>
#include <memory>

namespace m2m {

class NodeSubscription : public chip::app::ReadClient::Callback
{
public:
    NodeSubscription(chip::Controller::DeviceCommissioner & commissioner, NodeListener & listener, chip::NodeId node);
    ~NodeSubscription() override;

    CHIP_ERROR Start();

    // ReadClient::Callback
    void OnAttributeData(const chip::app::ConcreteDataAttributePath & path, chip::TLV::TLVReader * data,
                         const chip::app::StatusIB & status) override;
    void OnReportEnd() override;
    void NotifySubscriptionStillActive(const chip::app::ReadClient & client) override;
    void OnSubscriptionEstablished(chip::SubscriptionId subscriptionId) override;
    CHIP_ERROR OnResubscriptionNeeded(chip::app::ReadClient * client, CHIP_ERROR terminationCause) override;
    void OnError(CHIP_ERROR error) override;
    void OnDone(chip::app::ReadClient * client) override;

private:
    static void HandleRestartTimer(chip::System::Layer * layer, void * context);
    static void HandleGraceTimer(chip::System::Layer * layer, void * context);
    void SetReachable(bool reachable);

    chip::Controller::DeviceCommissioner & mCommissioner;
    NodeListener & mListener;
    chip::NodeId mNode;
    chip::app::AttributePathParams mPath; // 全通配
    std::unique_ptr<chip::app::ReadClient> mClient;
    unsigned mFailures = 0;
    bool mReachable    = false;
    bool mReported     = false; // 已通知过一次可达性
};

// 每个节点一个订阅。Matter 线程(或持 LockChipStack)调用。
class Subscriptions
{
public:
    void Init(chip::Controller::DeviceCommissioner & commissioner, NodeListener & listener);
    CHIP_ERROR Add(chip::NodeId node);
    void Remove(chip::NodeId node);
    void Clear();

private:
    chip::Controller::DeviceCommissioner * mCommissioner = nullptr;
    NodeListener * mListener                             = nullptr;
    std::map<chip::NodeId, std::unique_ptr<NodeSubscription>> mNodes;
};

} // namespace m2m
