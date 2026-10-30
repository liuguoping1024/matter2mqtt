#pragma once

#include <controller/CHIPDeviceController.h>
#include <lib/core/CHIPPersistentStorageDelegate.h>
#include <system/SystemClock.h>

#include <functional>
#include <string>
#include <vector>

namespace m2m {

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
    std::vector<uint8_t> threadDataset;
};

// 一次只处理一个配网。除 Init 外都在 Matter 线程(或持 LockChipStack)调用。
class Commissioning : public chip::Controller::DevicePairingDelegate
{
public:
    using DoneCallback = std::function<void(CHIP_ERROR error, chip::NodeId nodeId)>;

    CHIP_ERROR Init(chip::Controller::DeviceCommissioner & commissioner, chip::PersistentStorageDelegate & storage,
                    const std::string & fabricLabel);

    CHIP_ERROR Start(CommissionRequest request, DoneCallback done);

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
    DoneCallback mDone;

    chip::Callback::Callback<chip::OnDeviceConnected> mOnConnected;
    chip::Callback::Callback<chip::OnDeviceConnectionFailure> mOnConnectionFailure;

public:
    Commissioning() : mOnConnected(HandleConnected, this), mOnConnectionFailure(HandleConnectionFailure, this) {}
};

} // namespace m2m
