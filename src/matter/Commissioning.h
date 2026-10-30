#pragma once

#include "NodeEvents.h"

#include <controller/CHIPDeviceController.h>
#include <lib/core/CHIPPersistentStorageDelegate.h>
#include <system/SystemClock.h>

#include <functional>
#include <string>
#include <vector>

namespace m2m {

// 一次只处理一个配网。除 Init 外都在 Matter 线程(或持 LockChipStack)调用。
class Commissioning : public chip::Controller::DevicePairingDelegate
{
public:
    using DoneCallback = std::function<void(CHIP_ERROR error, chip::NodeId nodeId)>;

    CHIP_ERROR Init(chip::Controller::DeviceCommissioner & commissioner, chip::PersistentStorageDelegate & storage,
                    const std::string & fabricLabel);

    // threadDataset 已由调用者解析;request.threadDatasetHex 不再使用。
    CHIP_ERROR Start(CommissionRequest request, std::vector<uint8_t> threadDataset, DoneCallback done);

    // DevicePairingDelegate
    void OnPairingComplete(CHIP_ERROR error) override;
    void OnCommissioningFailure(chip::PeerId peerId, CHIP_ERROR error, chip::Controller::CommissioningStage stageFailed,
                                chip::Optional<chip::Credentials::AttestationVerificationResult> additionalErrorInfo) override;
    void OnCommissioningComplete(chip::NodeId nodeId, CHIP_ERROR error) override;

private:
    CHIP_ERROR AllocateNodeId(chip::NodeId & nodeId);
    CHIP_ERROR StartAttempt();
    void ScheduleRetry();
    void WriteFabricLabel();
    void Finish(CHIP_ERROR error);

    static void HandleRetryTimer(chip::System::Layer * layer, void * context);
    static void HandleTimeout(chip::System::Layer * layer, void * context);
    static void HandleConnected(void * context, chip::Messaging::ExchangeManager & exchangeManager,
                                const chip::SessionHandle & session);
    static void HandleConnectionFailure(void * context, const chip::ScopedNodeId & peerId, CHIP_ERROR error);

    chip::Controller::DeviceCommissioner * mCommissioner = nullptr;
    chip::PersistentStorageDelegate * mStorage           = nullptr;
    std::string mFabricLabel;

    bool mBusy        = false;
    bool mHoldsBle    = false;
    bool mRetryable   = true;
    unsigned mAttempt = 0;
    chip::NodeId mNodeId = chip::kUndefinedNodeId;
    CommissionRequest mRequest;
    std::vector<uint8_t> mThreadDataset;
    DoneCallback mDone;

    chip::Callback::Callback<chip::OnDeviceConnected> mOnConnected;
    chip::Callback::Callback<chip::OnDeviceConnectionFailure> mOnConnectionFailure;

public:
    Commissioning() : mOnConnected(HandleConnected, this), mOnConnectionFailure(HandleConnectionFailure, this) {}
};

} // namespace m2m
