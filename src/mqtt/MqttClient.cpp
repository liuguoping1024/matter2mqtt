#include "MqttClient.h"

#include "common/Log.h"

#include <chrono>
#include <cstdlib>
#include <mosquitto.h>
#include <thread>

namespace m2m {

namespace {

constexpr int kKeepAliveSeconds = 60;

bool ParseUrl(const std::string & url, std::string & host, int & port)
{
    const std::string scheme = "mqtt://";
    if (url.compare(0, scheme.size(), scheme) != 0)
    {
        Log(LogLevel::kError, "unsupported MQTT URL %s, only mqtt:// is supported", url.c_str());
        return false;
    }
    std::string rest = url.substr(scheme.size());
    rest             = rest.substr(0, rest.find('/'));
    const size_t colon = rest.rfind(':');
    host = rest.substr(0, colon);
    port = colon == std::string::npos ? 1883 : atoi(rest.c_str() + colon + 1);
    if (host.empty() || port <= 0 || port > 65535)
    {
        Log(LogLevel::kError, "invalid MQTT URL %s", url.c_str());
        return false;
    }
    return true;
}

} // namespace

MqttClient::~MqttClient()
{
    if (mClient != nullptr)
    {
        mosquitto_destroy(mClient);
        mosquitto_lib_cleanup();
    }
}

bool MqttClient::Start(const Config & config, ConnectHandler onConnect, MessageHandler onMessage)
{
    std::string host;
    int port = 0;
    if (!ParseUrl(config.url, host, port))
    {
        return false;
    }

    mOnConnect = std::move(onConnect);
    mOnMessage = std::move(onMessage);

    mosquitto_lib_init();
    mClient = mosquitto_new(config.clientId.c_str(), true, this);
    if (mClient == nullptr)
    {
        Log(LogLevel::kError, "cannot create MQTT client");
        return false;
    }
    mosquitto_connect_callback_set(mClient, HandleConnect);
    mosquitto_disconnect_callback_set(mClient, HandleDisconnect);
    mosquitto_message_callback_set(mClient, HandleMessage);
    mosquitto_publish_callback_set(mClient, HandlePublish);
    mosquitto_reconnect_delay_set(mClient, 2, 30, true);

    if (!config.username.empty())
    {
        mosquitto_username_pw_set(mClient, config.username.c_str(), config.password.empty() ? nullptr : config.password.c_str());
    }
    mosquitto_will_set(mClient, config.willTopic.c_str(), static_cast<int>(config.willPayload.size()), config.willPayload.c_str(), 1, true);

    // 异步连接:broker 不在也不阻塞启动,网络线程会一直重试。
    int result = mosquitto_connect_async(mClient, host.c_str(), port, kKeepAliveSeconds);
    if (result != MOSQ_ERR_SUCCESS)
    {
        Log(LogLevel::kWarning, "MQTT connect to %s:%d: %s, retrying in background", host.c_str(), port, mosquitto_strerror(result));
    }
    result = mosquitto_loop_start(mClient);
    if (result != MOSQ_ERR_SUCCESS)
    {
        Log(LogLevel::kError, "cannot start MQTT network thread: %s", mosquitto_strerror(result));
        return false;
    }
    return true;
}

void MqttClient::Subscribe(const std::vector<std::string> & filters)
{
    for (const std::string & filter : filters)
    {
        const int result = mosquitto_subscribe(mClient, nullptr, filter.c_str(), 0);
        if (result != MOSQ_ERR_SUCCESS)
        {
            Log(LogLevel::kWarning, "MQTT subscribe %s: %s", filter.c_str(), mosquitto_strerror(result));
        }
    }
}

void MqttClient::Publish(const std::string & topic, const std::string & payload, bool retain)
{
    if (!mConnected)
    {
        return;
    }
    const int result = mosquitto_publish(mClient, nullptr, topic.c_str(), static_cast<int>(payload.size()), payload.data(), 0, retain);
    if (result != MOSQ_ERR_SUCCESS)
    {
        Log(LogLevel::kWarning, "MQTT publish %s: %s", topic.c_str(), mosquitto_strerror(result));
    }
}

void MqttClient::Stop(const std::string & finalTopic, const std::string & finalPayload)
{
    if (mClient == nullptr)
    {
        return;
    }
    if (mConnected)
    {
        int messageId = 0;
        if (mosquitto_publish(mClient, &messageId, finalTopic.c_str(), static_cast<int>(finalPayload.size()), finalPayload.data(), 1,
                              true) == MOSQ_ERR_SUCCESS)
        {
            mFinalMessageId = messageId;
            for (int i = 0; i < 40 && !mFinalDelivered; i++)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
            }
        }
    }
    mosquitto_disconnect(mClient);
    mosquitto_loop_stop(mClient, false);
}

void MqttClient::HandleConnect(mosquitto *, void * context, int result)
{
    auto * self = static_cast<MqttClient *>(context);
    if (result != 0)
    {
        Log(LogLevel::kWarning, "MQTT broker refused connection: %s", mosquitto_connack_string(result));
        return;
    }
    Log(LogLevel::kInfo, "connected to MQTT broker");
    self->mConnected = true;
    self->mOnConnect();
}

void MqttClient::HandleDisconnect(mosquitto *, void * context, int result)
{
    auto * self      = static_cast<MqttClient *>(context);
    self->mConnected = false;
    if (result != 0)
    {
        Log(LogLevel::kWarning, "MQTT connection lost: %s", mosquitto_strerror(result));
    }
}

void MqttClient::HandleMessage(mosquitto *, void * context, const mosquitto_message * message)
{
    auto * self = static_cast<MqttClient *>(context);
    self->mOnMessage(message->topic, std::string(static_cast<const char *>(message->payload), static_cast<size_t>(message->payloadlen)));
}

void MqttClient::HandlePublish(mosquitto *, void * context, int messageId)
{
    auto * self = static_cast<MqttClient *>(context);
    if (messageId == self->mFinalMessageId)
    {
        self->mFinalDelivered = true;
    }
}

} // namespace m2m
