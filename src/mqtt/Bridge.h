#pragma once

#include "Discovery.h"
#include "MqttClient.h"
#include "common/HostWifi.h"
#include "common/Options.h"
#include "matter/NodeEvents.h"
#include "model/DeviceModel.h"

#include <cjson/cJSON.h>

#include <atomic>
#include <condition_variable>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace m2m {

// 现有 matterjs-server bridge 的 MQTT 接口,见其 docs/mqtt_api.md。
// 除 Start、Stop 外都在 Matter 线程运行:MQTT 回调经 post 转过来。不依赖 CHIP 头文件。
class Bridge : public ModelObserver
{
public:
    using Post = std::function<void(std::function<void()>)>;

    Bridge(const Options & options, ControllerApi & controller, DeviceModel & model, Post post, std::function<void()> restart);

    bool Start();
    void Stop();

    // ModelObserver
    void OnNodeStateChanged(uint64_t node) override;
    void OnNodeAvailabilityChanged(uint64_t node, bool available) override;

private:
    struct DeviceEntry
    {
        std::vector<uint16_t> onOffEndpoints;
        std::vector<uint16_t> relevantEndpoints;
        std::string lastState;
        DiscoveryMessages discovery;
    };

    // 回复 bridge/response,回显 transaction。
    class Responder;

    std::string Topic(const std::string & suffix) const { return mPrefix + "/" + suffix; }
    static std::string DeviceKey(uint64_t node) { return std::to_string(node); }

    void HandleConnected();
    void HandleMessage(const std::string & topic, const std::string & payload);
    void HandleDeviceCommand(const std::string & device, std::optional<uint16_t> endpoint, const std::optional<std::string> & attribute,
                             const std::string & payload);
    void HandleBridgeRequest(const std::string & command, const std::string & payload);
    void RunCommands(std::shared_ptr<std::vector<NodeCommand>> commands, size_t index);
    void ReconcileRetained(const std::string & topic, const std::string & payload);

    void Commission(const cJSON * args, std::shared_ptr<Responder> responder);
    void StartCommission(CommissionRequest request, bool wifiRequired, std::shared_ptr<Responder> responder);

    // 本机 Wi-Fi 凭据:拿到一次就存下来,以后不再查。在后台线程读,结果转回 Matter 线程。
    void WatchHostWifi();
    void ApplyHostWifi(HostWifiStatus status, const std::string & ssid, const std::string & password);
    std::string WifiUnavailableReason() const;
    std::optional<std::string> UpdateWifiInput(const std::optional<std::string> & ssid, const std::optional<std::string> & password,
                                               cJSON * data);

    void PublishAll();
    void PublishBridgeInfo();
    void PublishDevices(bool force);
    void PublishCommissionUi();
    void PublishCommissionStatus(const std::string & status);
    void PublishDeviceState(uint64_t node, bool force);
    void PublishBridgeDiscovery();
    void PublishDeviceDiscovery(uint64_t node, bool force);
    void RefreshDevice(uint64_t node);
    void RemoveDevice(uint64_t node);

    std::string StoredWifiSsid() const;
    std::string StoredWifiPassword() const;

    Options mOptions;
    ControllerApi & mController;
    DeviceModel & mModel;
    Post mPost;
    std::function<void()> mRestart;
    std::string mPrefix;
    MqttClient mClient;

    std::map<uint64_t, DeviceEntry> mDevices;
    std::string mLastDevices;
    DiscoveryMessages mBridgeDiscovery;
    bool mStarted = false;
    std::string mCommissionMode = "Auto";
    std::optional<std::string> mWifiInputSsid;
    std::optional<std::string> mWifiInputPassword;

    // 前端从 bridge/info 看到的状态。
    HostWifiStatus mHostWifiStatus = HostWifiStatus::kNotConnected;
    std::thread mWifiWatcher;
    std::mutex mWatcherMutex;
    std::condition_variable mWatcherWake;
    std::atomic<bool> mWifiKnown{ false };
    bool mStopping = false;
};

} // namespace m2m
