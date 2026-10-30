#pragma once

#include <string>

namespace m2m {

enum class HostWifiStatus
{
    kOk,
    kNoTool,               // 没有 nmcli
    kNotConnected,         // 没有 Wi-Fi 网卡,或当前没有连接
    kUnsupportedSecurity,  // 企业认证等,Matter 设备连不上
    kReadFailed,           // NetworkManager 没运行、读不到密码等
};

// 上报给前端的状态名。
const char * HostWifiStatusName(HostWifiStatus status);

// 从 NetworkManager 读本机当前连接的 Wi-Fi。阻塞,不要在 Matter 线程调用。开放网络的 password 为空。
HostWifiStatus ReadHostWifiCredentials(std::string & ssid, std::string & password);

} // namespace m2m
