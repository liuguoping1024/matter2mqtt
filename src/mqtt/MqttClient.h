#pragma once

#include <atomic>
#include <functional>
#include <string>
#include <vector>

struct mosquitto;
struct mosquitto_message;

namespace m2m {

// libmosquitto 封装。回调在 mosquitto 的网络线程,由使用者转到自己的线程。
// 断线自动重连;离线时的 QoS 0 发布直接丢弃,每次连上由使用者重发全部状态。
class MqttClient
{
public:
    struct Config
    {
        std::string url;
        std::string clientId;
        std::string username;
        std::string password;
        std::string willTopic;
        std::string willPayload;
    };

    using ConnectHandler = std::function<void()>;
    using MessageHandler = std::function<void(const std::string & topic, const std::string & payload)>;

    ~MqttClient();

    bool Start(const Config & config, ConnectHandler onConnect, MessageHandler onMessage);
    void Subscribe(const std::vector<std::string> & filters);
    void Publish(const std::string & topic, const std::string & payload, bool retain);

    // 尽力把最后一条消息发出去,再断开。
    void Stop(const std::string & finalTopic, const std::string & finalPayload);

private:
    static void HandleConnect(mosquitto * client, void * context, int result);
    static void HandleDisconnect(mosquitto * client, void * context, int result);
    static void HandleMessage(mosquitto * client, void * context, const mosquitto_message * message);
    static void HandlePublish(mosquitto * client, void * context, int messageId);

    mosquitto * mClient = nullptr;
    ConnectHandler mOnConnect;
    MessageHandler mOnMessage;
    std::atomic<bool> mConnected{ false };
    std::atomic<int> mFinalMessageId{ -1 };
    std::atomic<bool> mFinalDelivered{ false };
};

} // namespace m2m
