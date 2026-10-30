#include "Bridge.h"

#include "common/Log.h"
#include "model/SetCommands.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <cstring>

namespace m2m {

namespace {

constexpr char kVersion[]    = "0.1.0";
constexpr char kSecretMask[] = "********";

constexpr char kSettingWifiSsid[]      = "wifi_ssid";
constexpr char kSettingWifiPassword[]  = "wifi_password";
constexpr char kSettingThreadDataset[] = "thread_dataset";

constexpr std::chrono::seconds kHostWifiRetryInterval(60);

// 这些命令的单个值可以不写成 JSON,比如来自 HA 的文本实体。
const char * BareKeyOf(const std::string & command)
{
    if (command == "commission")
    {
        return "code";
    }
    if (command == "commission_mode")
    {
        return "mode";
    }
    if (command == "wifi_ssid")
    {
        return "ssid";
    }
    if (command == "wifi_password")
    {
        return "password";
    }
    if (command == "thread_dataset")
    {
        return "dataset";
    }
    return nullptr;
}

std::string Trim(const std::string & text)
{
    size_t start = 0;
    size_t end   = text.size();
    while (start < end && isspace(static_cast<unsigned char>(text[start])) != 0)
    {
        start++;
    }
    while (end > start && isspace(static_cast<unsigned char>(text[end - 1])) != 0)
    {
        end--;
    }
    return text.substr(start, end - start);
}

std::string ToJsonString(cJSON * json)
{
    char * printed   = cJSON_PrintUnformatted(json);
    std::string text = printed != nullptr ? printed : "";
    cJSON_free(printed);
    return text;
}

std::vector<std::string> Split(const std::string & text, char separator)
{
    std::vector<std::string> parts;
    size_t start = 0;
    while (true)
    {
        const size_t end = text.find(separator, start);
        parts.push_back(text.substr(start, end == std::string::npos ? end : end - start));
        if (end == std::string::npos)
        {
            return parts;
        }
        start = end + 1;
    }
}

bool IsAllDigits(const std::string & text)
{
    return !text.empty() && std::all_of(text.begin(), text.end(), [](unsigned char c) { return isdigit(c) != 0; });
}

std::optional<uint64_t> ParseNodeKey(const std::string & key)
{
    if (!IsAllDigits(key))
    {
        return std::nullopt;
    }
    return strtoull(key.c_str(), nullptr, 10);
}

std::optional<uint64_t> NodeIdOf(const cJSON * args)
{
    const cJSON * id = cJSON_GetObjectItemCaseSensitive(args, "id");
    if (cJSON_IsNumber(id) && id->valuedouble >= 0)
    {
        return static_cast<uint64_t>(id->valuedouble);
    }
    if (cJSON_IsString(id))
    {
        return ParseNodeKey(id->valuestring);
    }
    return std::nullopt;
}

const char * StringField(const cJSON * args, const char * name)
{
    const cJSON * item = cJSON_GetObjectItemCaseSensitive(args, name);
    return cJSON_IsString(item) ? item->valuestring : nullptr;
}

} // namespace

class Bridge::Responder
{
public:
    Responder(Bridge & bridge, std::string command, const cJSON * args) : mBridge(bridge), mCommand(std::move(command))
    {
        const cJSON * transaction = cJSON_GetObjectItemCaseSensitive(args, "transaction");
        mTransaction              = transaction != nullptr ? cJSON_Duplicate(transaction, true) : nullptr;
    }
    ~Responder() { cJSON_Delete(mTransaction); }

    // data 的所有权转给这里,可为 nullptr。
    void Ok(cJSON * data = nullptr)
    {
        cJSON * response = cJSON_CreateObject();
        cJSON_AddStringToObject(response, "status", "ok");
        cJSON_AddItemToObject(response, "data", data != nullptr ? data : cJSON_CreateObject());
        Send(response);
    }

    void Error(const std::string & message)
    {
        Log(LogLevel::kWarning, "bridge command \"%s\" failed: %s", mCommand.c_str(), message.c_str());
        cJSON * response = cJSON_CreateObject();
        cJSON_AddStringToObject(response, "status", "error");
        cJSON_AddStringToObject(response, "error", message.c_str());
        Send(response);
    }

private:
    void Send(cJSON * response)
    {
        if (mTransaction != nullptr)
        {
            cJSON_AddItemToObject(response, "transaction", cJSON_Duplicate(mTransaction, true));
        }
        mBridge.mClient.Publish(mBridge.Topic("bridge/response/" + mCommand), ToJsonString(response), false);
        cJSON_Delete(response);
    }

    Bridge & mBridge;
    std::string mCommand;
    cJSON * mTransaction;
};

Bridge::Bridge(const Options & options, ControllerApi & controller, DeviceModel & model, Post post, std::function<void()> restart) :
    mOptions(options), mController(controller), mModel(model), mPost(std::move(post)), mRestart(std::move(restart)),
    mPrefix(options.mqttPrefix)
{}

bool Bridge::Start()
{
    if (mPrefix.empty() || mPrefix.front() == '/' || mPrefix.back() == '/' ||
        mPrefix.find_first_of("+# \t\r\n") != std::string::npos)
    {
        Log(LogLevel::kError, "invalid MQTT topic prefix \"%s\"", mPrefix.c_str());
        return false;
    }

    MqttClient::Config config;
    config.url         = mOptions.mqttUrl;
    config.clientId    = mOptions.mqttClientId;
    config.username    = mOptions.mqttUsername;
    config.password    = mOptions.mqttPassword;
    config.willTopic   = Topic("bridge/state");
    config.willPayload = "{\"state\":\"offline\"}";

    if (!mClient.Start(
            config, [this] { mPost([this] { HandleConnected(); }); },
            [this](const std::string & topic, const std::string & payload) {
                mPost([this, topic, payload] { HandleMessage(topic, payload); });
            }))
    {
        return false;
    }

    mWifiKnown = !StoredWifiSsid().empty();
    if (!mWifiKnown)
    {
        mWifiWatcher = std::thread([this] { WatchHostWifi(); });
    }
    return true;
}

void Bridge::Stop()
{
    {
        std::lock_guard<std::mutex> lock(mWatcherMutex);
        mStopping = true;
    }
    mWatcherWake.notify_all();
    if (mWifiWatcher.joinable())
    {
        mWifiWatcher.join();
    }
    mClient.Stop(Topic("bridge/state"), "{\"state\":\"offline\"}");
}

void Bridge::HandleConnected()
{
    mClient.Subscribe({ Topic("+/set"), Topic("+/+/set"), Topic("+/set/+"), Topic("+/+/set/+"), Topic("+/get"), Topic("+/+/get"),
                        Topic("bridge/request/#") });
    PublishAll();
    // 在完整状态发布之后再订阅:broker 重放的 retained 才能和预期比较。
    mClient.Subscribe({ std::string(kDiscoveryPrefix) + "/+/+/+/config", Topic("+"), Topic("+/availability") });
}

void Bridge::PublishAll()
{
    PublishBridgeDiscovery();
    for (uint64_t node : mModel.Nodes())
    {
        RefreshDevice(node);
    }
    PublishDevices(true);
    PublishBridgeInfo();
    PublishCommissionUi();
    if (!mStarted)
    {
        // 新进程:重置配网界面。清空用一个空格,空的 retained 会被 broker 丢掉。
        mStarted = true;
        PublishCommissionStatus("idle");
        if (mOptions.commissionUiTopics)
        {
            mClient.Publish(Topic("bridge/commission_code"), " ", true);
        }
    }
    mClient.Publish(Topic("bridge/state"), "{\"state\":\"online\"}", true);
}

void Bridge::PublishBridgeDiscovery()
{
    mBridgeDiscovery.clear();
    if (mOptions.homeassistantDiscovery)
    {
        mBridgeDiscovery = BridgeDiscoveryMessages(mPrefix, kVersion, mOptions.commissionUiTopics);
    }
    for (const auto & message : mBridgeDiscovery)
    {
        mClient.Publish(message.first, message.second, true);
    }
}

void Bridge::PublishDeviceDiscovery(uint64_t node, bool force)
{
    auto entry = mDevices.find(node);
    if (entry == mDevices.end() || !mOptions.homeassistantDiscovery)
    {
        return;
    }
    DiscoveryMessages messages = DeviceDiscoveryMessages(mPrefix, kVersion, DeviceKey(node), mModel.AttributesOf(node));
    for (const auto & previous : entry->second.discovery)
    {
        if (messages.count(previous.first) == 0)
        {
            mClient.Publish(previous.first, "", true);
        }
    }
    for (const auto & message : messages)
    {
        auto known = entry->second.discovery.find(message.first);
        if (force || known == entry->second.discovery.end() || known->second != message.second)
        {
            mClient.Publish(message.first, message.second, true);
        }
    }
    entry->second.discovery = std::move(messages);
}

void Bridge::WatchHostWifi()
{
    // 开机时可能还没配好网(比如 supervisor 蓝牙配网之后才连上),没拿到就隔一会儿再查。
    while (!mWifiKnown)
    {
        std::string ssid;
        std::string password;
        const HostWifiStatus status = ReadHostWifiCredentials(ssid, password);
        mPost([this, status, ssid, password] { ApplyHostWifi(status, ssid, password); });

        std::unique_lock<std::mutex> lock(mWatcherMutex);
        if (mWatcherWake.wait_for(lock, kHostWifiRetryInterval, [this] { return mStopping || mWifiKnown.load(); }))
        {
            return;
        }
    }
}

void Bridge::ApplyHostWifi(HostWifiStatus status, const std::string & ssid, const std::string & password)
{
    if (!StoredWifiSsid().empty())
    {
        // 期间用户用 wifi_* 命令指定过,以用户的为准。
        mWifiKnown = true;
    }
    else if (status == HostWifiStatus::kOk)
    {
        // 记下来下次用:换 Wi-Fi 要恢复出厂,这份凭据不会过期。
        mModel.SetSetting(kSettingWifiSsid, ssid);
        mModel.SetSetting(kSettingWifiPassword, password);
        mWifiKnown = true;
        Log(LogLevel::kInfo, "remembered this device's Wi-Fi network \"%s\" for commissioning", ssid.c_str());
    }
    const bool changed = status != mHostWifiStatus || mWifiKnown;
    mHostWifiStatus    = status;
    if (mWifiKnown)
    {
        mWatcherWake.notify_all();
    }
    if (changed)
    {
        PublishBridgeInfo();
        PublishCommissionUi();
    }
}

std::string Bridge::WifiUnavailableReason() const
{
    switch (mHostWifiStatus)
    {
    case HostWifiStatus::kNoTool:
        return "nmcli is not available on this device";
    case HostWifiStatus::kUnsupportedSecurity:
        return "this device's Wi-Fi uses a security type Matter devices cannot join";
    case HostWifiStatus::kReadFailed:
        return "cannot read this device's Wi-Fi from NetworkManager";
    default:
        return "this device is not connected to Wi-Fi";
    }
}

void Bridge::PublishBridgeInfo()
{
    cJSON * info = cJSON_CreateObject();
    cJSON_AddStringToObject(info, "version", kVersion);
    cJSON_AddBoolToObject(info, "ble_enabled", true);
    cJSON_AddBoolToObject(info, "ble_proxy_enabled", false);
    cJSON_AddStringToObject(info, "prefix", mPrefix.c_str());

    // 给前端:配 Wi-Fi 设备的凭据有没有。没有时 status 说明原因,前端要提醒用户。不含密码。
    cJSON * wifi             = cJSON_AddObjectToObject(info, "wifi");
    const std::string ssid   = StoredWifiSsid();
    const bool configured    = !ssid.empty();
    cJSON_AddBoolToObject(wifi, "configured", configured);
    if (configured)
    {
        cJSON_AddStringToObject(wifi, "ssid", ssid.c_str());
    }
    cJSON_AddStringToObject(wifi, "status", configured ? "ok" : HostWifiStatusName(mHostWifiStatus));
    mClient.Publish(Topic("bridge/info"), ToJsonString(info), true);
    cJSON_Delete(info);
}

void Bridge::PublishDevices(bool force)
{
    cJSON * devices = cJSON_CreateArray();
    for (uint64_t node : mModel.Nodes())
    {
        const NodeAttributes & attributes = mModel.AttributesOf(node);
        cJSON * device                    = cJSON_CreateObject();
        cJSON_AddStringToObject(device, "id", DeviceKey(node).c_str());
        cJSON_AddNumberToObject(device, "node_id", static_cast<double>(node));
        cJSON_AddBoolToObject(device, "available", mModel.IsReachable(node));
        cJSON_AddBoolToObject(device, "is_bridge", false);
        const auto addString = [&](const char * key, uint32_t attribute) {
            const std::optional<std::string> value = StringAttribute(attributes, 0, ClusterId::kBasicInformation, attribute);
            if (value)
            {
                cJSON_AddStringToObject(device, key, value->c_str());
            }
        };
        addString("vendor_name", 1);
        addString("product_name", 3);
        addString("node_label", 5);
        addString("serial_number", 15);
        addString("unique_id", 18);
        cJSON * endpoints = cJSON_AddArrayToObject(device, "onoff_endpoints");
        for (uint16_t endpoint : OnOffEndpointsOf(attributes))
        {
            cJSON_AddItemToArray(endpoints, cJSON_CreateNumber(endpoint));
        }
        cJSON_AddItemToArray(devices, device);
    }
    const std::string text = ToJsonString(devices);
    cJSON_Delete(devices);
    if (force || text != mLastDevices)
    {
        mLastDevices = text;
        mClient.Publish(Topic("bridge/devices"), text, true);
    }
}

void Bridge::PublishCommissionUi()
{
    if (!mOptions.commissionUiTopics)
    {
        return;
    }
    const std::string ssid     = mWifiInputSsid.value_or(StoredWifiSsid());
    const std::string password = mWifiInputPassword.value_or(StoredWifiPassword());
    mClient.Publish(Topic("bridge/wifi_ssid"), ssid, true);
    mClient.Publish(Topic("bridge/wifi_password"), password.empty() ? "" : kSecretMask, true);
    mClient.Publish(Topic("bridge/thread_dataset"), mModel.GetSetting(kSettingThreadDataset).empty() ? "" : kSecretMask, true);
    mClient.Publish(Topic("bridge/commission_mode"), mCommissionMode, true);
}

void Bridge::PublishCommissionStatus(const std::string & status)
{
    if (mOptions.commissionUiTopics)
    {
        mClient.Publish(Topic("bridge/commission_status"), status, true);
    }
}

void Bridge::PublishDeviceState(uint64_t node, bool force)
{
    auto entry = mDevices.find(node);
    if (entry == mDevices.end())
    {
        return;
    }
    cJSON * state = DeviceStateJson(mModel.AttributesOf(node));
    if (state->child != nullptr)
    {
        const std::string text = ToJsonString(state);
        // 只在内容变化时发布;Wi-Fi 灯 2 s 一次的报告和无关属性的变化到这里就停了。
        if (force || text != entry->second.lastState)
        {
            entry->second.lastState = text;
            mClient.Publish(Topic(DeviceKey(node)), text, true);
        }
    }
    cJSON_Delete(state);
}

void Bridge::RefreshDevice(uint64_t node)
{
    DeviceEntry & entry               = mDevices[node];
    const NodeAttributes & attributes = mModel.AttributesOf(node);
    entry.onOffEndpoints              = OnOffEndpointsOf(attributes);
    entry.relevantEndpoints           = RelevantEndpointsOf(attributes);

    // 旧版 bridge 按 endpoint 分 topic,清掉可能留下的 retained。
    for (uint16_t endpoint : entry.relevantEndpoints)
    {
        mClient.Publish(Topic(DeviceKey(node) + "/" + std::to_string(endpoint)), "", true);
    }
    PublishDeviceDiscovery(node, true);
    mClient.Publish(Topic(DeviceKey(node) + "/availability"), mModel.IsReachable(node) ? "online" : "offline", true);
    PublishDeviceState(node, true);
}

void Bridge::RemoveDevice(uint64_t node)
{
    auto entry = mDevices.find(node);
    if (entry != mDevices.end())
    {
        for (const auto & message : entry->second.discovery)
        {
            mClient.Publish(message.first, "", true);
        }
        mClient.Publish(Topic(DeviceKey(node)), "", true);
        for (uint16_t endpoint : entry->second.relevantEndpoints)
        {
            mClient.Publish(Topic(DeviceKey(node) + "/" + std::to_string(endpoint)), "", true);
        }
        mClient.Publish(Topic(DeviceKey(node) + "/availability"), "", true);
        mDevices.erase(entry);
    }
    mModel.RemoveNode(node);
    PublishDevices(false);
}

void Bridge::OnNodeStateChanged(uint64_t node)
{
    auto entry = mDevices.find(node);
    if (entry == mDevices.end())
    {
        return;
    }
    const NodeAttributes & attributes = mModel.AttributesOf(node);
    entry->second.onOffEndpoints      = OnOffEndpointsOf(attributes);
    entry->second.relevantEndpoints   = RelevantEndpointsOf(attributes);
    PublishDeviceDiscovery(node, false);
    PublishDevices(false);
    PublishDeviceState(node, false);
}

void Bridge::OnNodeAvailabilityChanged(uint64_t node, bool available)
{
    mClient.Publish(Topic(DeviceKey(node) + "/availability"), available ? "online" : "offline", true);
    PublishDevices(false);
}

void Bridge::HandleMessage(const std::string & topic, const std::string & payload)
{
    if (topic.compare(0, strlen(kDiscoveryPrefix) + 1, std::string(kDiscoveryPrefix) + "/") == 0)
    {
        ReconcileRetained(topic, payload);
        return;
    }
    const std::string requestPrefix = Topic("bridge/request/");
    if (topic.compare(0, requestPrefix.size(), requestPrefix) == 0)
    {
        const std::string command = topic.substr(requestPrefix.size());
        if (!command.empty())
        {
            HandleBridgeRequest(command, payload);
        }
        return;
    }
    if (topic.compare(0, mPrefix.size() + 1, mPrefix + "/") != 0)
    {
        return;
    }

    std::vector<std::string> segments = Split(topic.substr(mPrefix.size() + 1), '/');
    const std::string last            = segments.back();
    const std::string beforeLast      = segments.size() >= 2 ? segments[segments.size() - 2] : "";
    bool isGet                        = false;
    std::optional<std::string> attribute;
    if (last == "set" || last == "get")
    {
        isGet = last == "get";
        segments.pop_back();
    }
    else if (beforeLast == "set" && !last.empty())
    {
        attribute = last;
        segments.resize(segments.size() - 2);
    }
    else
    {
        // 不是命令:唯一可能是我们自己的 retained。
        ReconcileRetained(topic, payload);
        return;
    }

    if (segments.empty() || segments[0].empty() || segments[0] == "bridge" || segments.size() > 2)
    {
        return;
    }
    std::optional<uint16_t> endpoint;
    if (segments.size() == 2)
    {
        if (!IsAllDigits(segments[1]))
        {
            return;
        }
        endpoint = static_cast<uint16_t>(strtoul(segments[1].c_str(), nullptr, 10));
    }

    const std::optional<uint64_t> node = ParseNodeKey(segments[0]);
    if (!node || mDevices.count(*node) == 0)
    {
        Log(LogLevel::kWarning, "ignoring command for unknown device \"%s\"", segments[0].c_str());
        return;
    }
    if (isGet)
    {
        // 订阅一直在,缓存就是设备的当前状态,不再单独读一次。
        PublishDeviceState(*node, true);
        return;
    }
    HandleDeviceCommand(segments[0], endpoint, attribute, payload);
}

void Bridge::HandleDeviceCommand(const std::string & device, std::optional<uint16_t> endpoint,
                                 const std::optional<std::string> & attribute, const std::string & payload)
{
    const uint64_t node         = strtoull(device.c_str(), nullptr, 10);
    const DeviceEntry & entry   = mDevices[node];
    const NodeAttributes & attrs = mModel.AttributesOf(node);

    const std::vector<uint16_t> & onOff = entry.onOffEndpoints;
    if (onOff.empty() || (endpoint && std::find(onOff.begin(), onOff.end(), *endpoint) == onOff.end()))
    {
        Log(LogLevel::kWarning, "device \"%s\" has no OnOff support on that endpoint", device.c_str());
        return;
    }
    const uint16_t defaultEndpoint = endpoint.value_or(onOff[0]);

    cJSON * message = SetMessageOf(payload, attribute);
    if (message == nullptr)
    {
        Log(LogLevel::kWarning, "ignoring unsupported set payload for \"%s\": %s", device.c_str(), payload.c_str());
        return;
    }

    for (const auto & part : SplitByEndpointSuffix(message, onOff, defaultEndpoint))
    {
        auto commands = std::make_shared<std::vector<NodeCommand>>();
        std::vector<std::string> warnings;
        ParseSetObject(part.second, LightCapabilitiesOf(attrs, part.first), OnOffValueOf(attrs, part.first), *commands, warnings);
        cJSON_Delete(part.second);
        for (const std::string & warning : warnings)
        {
            Log(LogLevel::kWarning, "set for \"%s\": %s", device.c_str(), warning.c_str());
        }
        for (NodeCommand & command : *commands)
        {
            command.node     = node;
            command.endpoint = part.first;
        }
        RunCommands(commands, 0);
    }
    cJSON_Delete(message);
}

// 按顺序执行,一条失败只记日志,不影响后面的。
void Bridge::RunCommands(std::shared_ptr<std::vector<NodeCommand>> commands, size_t index)
{
    if (index >= commands->size())
    {
        return;
    }
    const NodeCommand & command = (*commands)[index];
    mController.SendCommand(command, [this, commands, index](const std::string & error) {
        if (!error.empty())
        {
            Log(LogLevel::kWarning, "command failed for node %llu: %s", static_cast<unsigned long long>((*commands)[index].node), error.c_str());
        }
        RunCommands(commands, index + 1);
    });
}

void Bridge::ReconcileRetained(const std::string & topic, const std::string & payload)
{
    if (Trim(payload).empty())
    {
        return;
    }
    if (topic.compare(0, strlen(kDiscoveryPrefix) + 1, std::string(kDiscoveryPrefix) + "/") == 0)
    {
        // 只动能证明是自己的:payload 里引用了本 bridge 的前缀(引号保证是完整前缀)。
        if (payload.find("\"" + mPrefix + "/") == std::string::npos || mBridgeDiscovery.count(topic) != 0)
        {
            return;
        }
        for (const auto & device : mDevices)
        {
            if (device.second.discovery.count(topic) != 0)
            {
                return;
            }
        }
        Log(LogLevel::kInfo, "clearing stale discovery topic %s", topic.c_str());
        mClient.Publish(topic, "", true);
        return;
    }
    const std::vector<std::string> segments = Split(topic.substr(mPrefix.size() + 1), '/');
    const bool isDeviceTopic = segments.size() == 1 || (segments.size() == 2 && segments[1] == "availability");
    if (!isDeviceTopic || segments[0].empty() || segments[0] == "bridge")
    {
        return;
    }
    const std::optional<uint64_t> node = ParseNodeKey(segments[0]);
    if (node && mDevices.count(*node) != 0)
    {
        return;
    }
    Log(LogLevel::kInfo, "clearing stale retained topic %s", topic.c_str());
    mClient.Publish(topic, "", true);
}

std::string Bridge::StoredWifiSsid() const
{
    const std::string stored = mModel.GetSetting(kSettingWifiSsid);
    return stored.empty() ? mOptions.wifiSsid : stored;
}

std::string Bridge::StoredWifiPassword() const
{
    const std::string stored = mModel.GetSetting(kSettingWifiPassword);
    return stored.empty() ? mOptions.wifiPassword : stored;
}

// HA 用两个单值文本框分别输入 SSID 和密码,两半都有了才保存。返回 false 对应的错误由调用者处理。
std::optional<std::string> Bridge::UpdateWifiInput(const std::optional<std::string> & ssid, const std::optional<std::string> & password,
                                                   cJSON * data)
{
    if (ssid)
    {
        mWifiInputSsid = ssid;
    }
    if (password)
    {
        mWifiInputPassword = password;
    }
    const std::string storedSsid = StoredWifiSsid();
    const std::string newSsid    = mWifiInputSsid.value_or(storedSsid);
    std::string newPassword;
    if (mWifiInputPassword)
    {
        newPassword = *mWifiInputPassword;
    }
    else if (!newSsid.empty() && newSsid == storedSsid)
    {
        newPassword = StoredWifiPassword();
    }
    if (newSsid.empty() || newPassword.empty())
    {
        cJSON_AddStringToObject(data, "pending", newSsid.empty() ? "ssid" : "password");
        return std::nullopt;
    }
    mModel.SetSetting(kSettingWifiSsid, newSsid);
    mModel.SetSetting(kSettingWifiPassword, newPassword);
    mWifiInputSsid.reset();
    mWifiInputPassword.reset();
    mWifiKnown = true;
    mWatcherWake.notify_all();
    PublishBridgeInfo();
    cJSON_AddStringToObject(data, "ssid", newSsid.c_str());
    return newSsid;
}

void Bridge::Commission(const cJSON * args, std::shared_ptr<Responder> responder)
{
    const char * code = StringField(args, "code");
    if (code == nullptr || code[0] == '\0')
    {
        responder->Error("expected {\"code\": \"<QR or manual pairing code>\"}");
        return;
    }

    const cJSON * networkItem  = cJSON_GetObjectItemCaseSensitive(args, "network");
    const cJSON * onlyItem     = cJSON_GetObjectItemCaseSensitive(args, "network_only");
    std::string network;
    bool networkOnly = cJSON_IsTrue(onlyItem);
    if (networkItem == nullptr && onlyItem == nullptr)
    {
        // 只有配网码:用当前选择的配网模式。
        if (mCommissionMode == "WiFi")
        {
            network = "wifi";
        }
        else if (mCommissionMode == "Thread")
        {
            network = "thread";
        }
        else if (mCommissionMode == "Existing (IP)")
        {
            networkOnly = true;
        }
    }
    else if (networkItem != nullptr)
    {
        if (!cJSON_IsString(networkItem) || (strcmp(networkItem->valuestring, "wifi") != 0 && strcmp(networkItem->valuestring, "thread") != 0))
        {
            responder->Error("\"network\" must be \"wifi\" or \"thread\"");
            return;
        }
        network = networkItem->valuestring;
    }

    CommissionRequest request;
    request.code = code;
    if (networkOnly)
    {
        request.network = CommissionNetwork::kNetworkOnly;
        StartCommission(std::move(request), false, responder);
        return;
    }
    request.network = network == "wifi" ? CommissionNetwork::kWifi : (network == "thread" ? CommissionNetwork::kThread : CommissionNetwork::kAuto);
    if (network != "wifi")
    {
        request.threadDatasetHex = mModel.GetSetting(kSettingThreadDataset);
    }
    const bool wifiRequired = network == "wifi";
    if (network == "thread")
    {
        StartCommission(std::move(request), false, responder);
        return;
    }

    request.wifiSsid     = StoredWifiSsid();
    request.wifiPassword = StoredWifiPassword();
    if (!request.wifiSsid.empty())
    {
        StartCommission(std::move(request), wifiRequired, responder);
        return;
    }

    // 还没有凭据:再查一次本机(不等后台的下一轮)。nmcli 会阻塞,不能在 Matter 线程做。
    std::thread([this, request = std::move(request), wifiRequired, responder]() mutable {
        std::string ssid;
        std::string password;
        const HostWifiStatus status = ReadHostWifiCredentials(ssid, password);
        mPost([this, request = std::move(request), wifiRequired, responder, status, ssid, password]() mutable {
            ApplyHostWifi(status, ssid, password);
            request.wifiSsid     = StoredWifiSsid();
            request.wifiPassword = StoredWifiPassword();
            StartCommission(std::move(request), wifiRequired, responder);
        });
    }).detach();
}

void Bridge::StartCommission(CommissionRequest request, bool wifiRequired, std::shared_ptr<Responder> responder)
{
    const bool noWifi = request.network != CommissionNetwork::kThread && request.network != CommissionNetwork::kNetworkOnly && request.wifiSsid.empty();
    if (wifiRequired && noWifi)
    {
        responder->Error("no WiFi credentials: " + WifiUnavailableReason() + "; connect it to Wi-Fi or set WiFi SSID and password first");
        return;
    }

    PublishCommissionStatus("commissioning...");
    if (mOptions.commissionUiTopics)
    {
        mClient.Publish(Topic("bridge/commission_code"), " ", true);
    }

    const std::string hint = noWifi ? " (no WiFi credentials: " + WifiUnavailableReason() + ")" : "";
    mController.Commission(std::move(request), [this, responder, hint](const std::string & error, uint64_t node) {
        if (!error.empty())
        {
            // Auto 模式没有 Wi-Fi 凭据时仍会试(设备可能是 Thread 的),失败了要告诉前端可能的原因。
            PublishCommissionStatus("error: " + error + hint);
            responder->Error(error + hint);
            return;
        }
        mModel.AddNode(node);
        mController.Subscribe(node);
        RefreshDevice(node);
        PublishDevices(false);
        PublishCommissionStatus("ok: node " + std::to_string(node));
        cJSON * data = cJSON_CreateObject();
        cJSON_AddNumberToObject(data, "node_id", static_cast<double>(node));
        responder->Ok(data);
    });
}

void Bridge::HandleBridgeRequest(const std::string & command, const std::string & payload)
{
    Log(LogLevel::kInfo, "bridge command \"%s\" requested", command.c_str());

    cJSON * args              = nullptr;
    const std::string trimmed = Trim(payload);
    const char * bareKey      = BareKeyOf(command);
    if (!trimmed.empty())
    {
        cJSON * parsed = cJSON_Parse(trimmed.c_str());
        if (cJSON_IsObject(parsed))
        {
            args = parsed;
        }
        else if (bareKey != nullptr)
        {
            // 裸的数字要保留原样(配网码、十六进制 dataset),不能转成数字。
            args = cJSON_CreateObject();
            cJSON_AddStringToObject(args, bareKey, cJSON_IsString(parsed) ? parsed->valuestring : trimmed.c_str());
            cJSON_Delete(parsed);
        }
        else
        {
            cJSON_Delete(parsed);
            Responder(*this, command, nullptr).Error("payload must be a JSON object");
            return;
        }
    }
    if (args == nullptr)
    {
        args = cJSON_CreateObject();
    }

    auto responder       = std::make_shared<Responder>(*this, command, args);
    const cJSON * idItem = cJSON_GetObjectItemCaseSensitive(args, "id");
    const auto echoId    = [idItem](cJSON * data) {
        if (idItem != nullptr)
        {
            cJSON_AddItemToObject(data, "id", cJSON_Duplicate(idItem, true));
        }
    };
    const std::optional<uint64_t> node = NodeIdOf(args);

    if (command == "commission")
    {
        Commission(args, responder);
    }
    else if (command == "commission_mode")
    {
        const char * mode = StringField(args, "mode");
        if (mode == nullptr || (strcmp(mode, "Auto") != 0 && strcmp(mode, "WiFi") != 0 && strcmp(mode, "Thread") != 0 && strcmp(mode, "Existing (IP)") != 0))
        {
            responder->Error("\"mode\" must be one of: Auto, WiFi, Thread, Existing (IP)");
        }
        else
        {
            mCommissionMode = mode;
            cJSON * data    = cJSON_CreateObject();
            cJSON_AddStringToObject(data, "mode", mode);
            responder->Ok(data);
        }
        PublishCommissionUi();
    }
    else if (command == "wifi_credentials")
    {
        const char * ssid        = StringField(args, "ssid");
        const char * credentials = StringField(args, "credentials");
        if (ssid == nullptr || ssid[0] == '\0' || credentials == nullptr)
        {
            responder->Error("expected {\"ssid\": \"...\", \"credentials\": \"...\"}");
        }
        else
        {
            mModel.SetSetting(kSettingWifiSsid, ssid);
            mModel.SetSetting(kSettingWifiPassword, credentials);
            mWifiKnown = true;
            mWatcherWake.notify_all();
            PublishBridgeInfo();
            cJSON * data = cJSON_CreateObject();
            cJSON_AddStringToObject(data, "ssid", ssid);
            responder->Ok(data);
        }
        PublishCommissionUi();
    }
    else if (command == "wifi_ssid" || command == "wifi_password")
    {
        const bool isSsid  = command == "wifi_ssid";
        const char * value = StringField(args, isSsid ? "ssid" : "password");
        if (value == nullptr || value[0] == '\0')
        {
            responder->Error(isSsid ? "expected {\"ssid\": \"...\"}" : "expected {\"password\": \"...\"}");
        }
        else
        {
            cJSON * data = cJSON_CreateObject();
            UpdateWifiInput(isSsid ? std::optional<std::string>(value) : std::nullopt, isSsid ? std::nullopt : std::optional<std::string>(value), data);
            responder->Ok(data);
        }
        PublishCommissionUi();
    }
    else if (command == "thread_dataset")
    {
        const char * dataset = StringField(args, "dataset");
        if (dataset == nullptr || dataset[0] == '\0')
        {
            responder->Error("expected {\"dataset\": \"<hex TLV>\"}");
        }
        else
        {
            mModel.SetSetting(kSettingThreadDataset, dataset);
            responder->Ok();
        }
        PublishCommissionUi();
    }
    else if (command == "restart")
    {
        responder->Ok();
        mRestart();
    }
    else if (command == "device/ota_update/check" || command == "device/ota_update/update")
    {
        responder->Error("not supported yet");
    }
    else if (command == "device/remove" || command == "device/interview" || command == "device/rename" || command == "device/share")
    {
        if (!node)
        {
            responder->Error("expected {\"id\": <node id>}");
        }
        else if (mDevices.count(*node) == 0)
        {
            responder->Error("unknown node " + std::to_string(*node));
        }
        else if (command == "device/remove")
        {
            cJSON * id = idItem != nullptr ? cJSON_Duplicate(idItem, true) : nullptr;
            uint64_t target = *node;
            mController.RemoveNode(target, mModel.IsReachable(target), [this, responder, target, id](const std::string & error) {
                if (!error.empty())
                {
                    // 设备可能已经不在了;不能让用户卡在一个删不掉的设备上,本地照样清掉。
                    Log(LogLevel::kWarning, "node %llu did not confirm leaving the fabric: %s", static_cast<unsigned long long>(target), error.c_str());
                }
                RemoveDevice(target);
                cJSON * data = cJSON_CreateObject();
                if (id != nullptr)
                {
                    cJSON_AddItemToObject(data, "id", id);
                }
                responder->Ok(data);
            });
        }
        else if (command == "device/interview")
        {
            cJSON * id = idItem != nullptr ? cJSON_Duplicate(idItem, true) : nullptr;
            mController.Interview(*node, [responder, id](const std::string & error) {
                if (!error.empty())
                {
                    cJSON_Delete(id);
                    responder->Error(error);
                    return;
                }
                cJSON * data = cJSON_CreateObject();
                if (id != nullptr)
                {
                    cJSON_AddItemToObject(data, "id", id);
                }
                responder->Ok(data);
            });
        }
        else if (command == "device/rename")
        {
            const char * name = StringField(args, "name");
            if (name == nullptr)
            {
                responder->Error("expected {\"id\": <node id>, \"name\": \"...\"}");
            }
            else
            {
                cJSON * data = cJSON_CreateObject();
                echoId(data);
                cJSON_AddStringToObject(data, "name", name);
                mController.WriteNodeLabel(*node, name, [responder, data](const std::string & error) {
                    if (!error.empty())
                    {
                        cJSON_Delete(data);
                        responder->Error(error);
                        return;
                    }
                    responder->Ok(data);
                });
            }
        }
        else
        {
            cJSON * id = idItem != nullptr ? cJSON_Duplicate(idItem, true) : nullptr;
            mController.OpenCommissioningWindow(*node, [responder, id](const std::string & error, const std::string & manualCode, const std::string & qrCode) {
                if (!error.empty())
                {
                    cJSON_Delete(id);
                    responder->Error(error);
                    return;
                }
                cJSON * data = cJSON_CreateObject();
                if (id != nullptr)
                {
                    cJSON_AddItemToObject(data, "id", id);
                }
                cJSON_AddStringToObject(data, "manual_code", manualCode.c_str());
                cJSON_AddStringToObject(data, "qr_code", qrCode.c_str());
                responder->Ok(data);
            });
        }
    }
    else
    {
        responder->Error("unknown command \"" + command + "\"");
    }
    cJSON_Delete(args);
}

} // namespace m2m
