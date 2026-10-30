#pragma once

#include <cstdint>
#include <string>

namespace m2m {

// 参数表与默认值见 Options.cpp 和 doc/plan.md「启动参数」。
struct Options
{
    std::string storagePath;
    uint16_t vendorId;
    uint64_t fabricId;
    std::string defaultFabricLabel;
    std::string logLevel;
    std::string logLevelSdk;
    std::string logFile;
    std::string primaryInterface;
    uint32_t bluetoothAdapter;
    std::string paaRootCertDir;
    bool enableTestNetDcl;
    std::string mqttUrl;
    std::string mqttPrefix;
    std::string mqttClientId;
    // 只能来自配置文件。
    std::string mqttUsername;
    std::string mqttPassword;
    std::string wifiSsid;
    std::string wifiPassword;
    // 开发用的配网入口,MQTT 接入后移除。
    std::string devCommission;
    std::string devNetwork;
};

enum class ParseStatus
{
    kOk,
    kExit,  // 如 --help,正常退出
    kError, // 错误已打印到 stderr
};

// 优先级:命令行 > 环境变量 > 配置文件 > 默认值。
ParseStatus ParseOptions(int argc, char * argv[], Options & options);

} // namespace m2m
