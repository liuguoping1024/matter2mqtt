#include "HostWifi.h"

#include "common/Log.h"

#include <cerrno>
#include <cstdlib>
#include <csignal>
#include <cstring>
#include <ctime>
#include <poll.h>
#include <sstream>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace m2m {

namespace {

constexpr int kCommandTimeoutSeconds = 5;
constexpr int kFirstFiveGhzMhz       = 5000;
constexpr int kExecFailedStatus      = 127;

enum class RunResult
{
    kOk,
    kNoTool,
    kFailed,
};

// 直接 exec,不经过 shell:连接名是用户起的,不能拼进命令行。
RunResult RunNmcli(const std::vector<std::string> & arguments, std::string & output)
{
    int pipeFds[2];
    if (pipe(pipeFds) != 0)
    {
        return RunResult::kFailed;
    }

    std::vector<char *> argv;
    argv.push_back(const_cast<char *>("nmcli"));
    for (const std::string & argument : arguments)
    {
        argv.push_back(const_cast<char *>(argument.c_str()));
    }
    argv.push_back(nullptr);

    const pid_t child = fork();
    if (child < 0)
    {
        close(pipeFds[0]);
        close(pipeFds[1]);
        return RunResult::kFailed;
    }
    if (child == 0)
    {
        dup2(pipeFds[1], STDOUT_FILENO);
        close(pipeFds[0]);
        close(pipeFds[1]);
        execvp("nmcli", argv.data());
        _exit(kExecFailedStatus);
    }
    close(pipeFds[1]);

    output.clear();
    const time_t deadline = time(nullptr) + kCommandTimeoutSeconds;
    bool timedOut         = false;
    while (true)
    {
        const time_t remaining = deadline - time(nullptr);
        if (remaining <= 0)
        {
            timedOut = true;
            break;
        }
        pollfd descriptor = { pipeFds[0], POLLIN, 0 };
        const int ready   = poll(&descriptor, 1, static_cast<int>(remaining) * 1000);
        if (ready < 0 && errno == EINTR)
        {
            continue;
        }
        if (ready <= 0)
        {
            timedOut = ready == 0;
            break;
        }
        char buffer[512];
        const ssize_t count = read(pipeFds[0], buffer, sizeof(buffer));
        if (count <= 0)
        {
            break;
        }
        output.append(buffer, static_cast<size_t>(count));
    }
    close(pipeFds[0]);

    if (timedOut)
    {
        kill(child, SIGKILL);
    }
    int status = 0;
    waitpid(child, &status, 0);

    while (!output.empty() && (output.back() == '\n' || output.back() == '\r'))
    {
        output.pop_back();
    }
    if (timedOut || !WIFEXITED(status))
    {
        return RunResult::kFailed;
    }
    if (WEXITSTATUS(status) == kExecFailedStatus)
    {
        return RunResult::kNoTool;
    }
    return WEXITSTATUS(status) == 0 ? RunResult::kOk : RunResult::kFailed;
}

// `nmcli -g A,B device` 的一行是 a:b。
std::string WifiDeviceFrom(const std::string & output)
{
    std::istringstream lines(output);
    std::string line;
    while (std::getline(lines, line))
    {
        const std::string suffix = ":wifi";
        if (line.size() > suffix.size() && line.compare(line.size() - suffix.size(), suffix.size(), suffix) == 0)
        {
            return line.substr(0, line.size() - suffix.size());
        }
    }
    return "";
}

// 大部分 Matter Wi-Fi 设备只支持 2.4 GHz。Hub 在 5 GHz 上时配网很可能失败,但同名网络可能双频,只提醒。
void WarnIfFiveGhz(const std::string & device)
{
    std::string output;
    if (RunNmcli({ "-g", "IN-USE,FREQ", "device", "wifi", "list", "ifname", device, "--rescan", "no" }, output) != RunResult::kOk)
    {
        return;
    }
    std::istringstream lines(output);
    std::string line;
    while (std::getline(lines, line))
    {
        if (line.rfind("*:", 0) == 0 && atoi(line.c_str() + 2) >= kFirstFiveGhzMhz)
        {
            Log(LogLevel::kWarning, "this device is on 5 GHz Wi-Fi; most Matter devices only support 2.4 GHz");
        }
    }
}

} // namespace

const char * HostWifiStatusName(HostWifiStatus status)
{
    switch (status)
    {
    case HostWifiStatus::kOk:
        return "ok";
    case HostWifiStatus::kNoTool:
        return "no_tool";
    case HostWifiStatus::kNotConnected:
        return "not_connected";
    case HostWifiStatus::kUnsupportedSecurity:
        return "unsupported_security";
    case HostWifiStatus::kReadFailed:
        return "read_failed";
    }
    return "read_failed";
}

HostWifiStatus ReadHostWifiCredentials(std::string & ssid, std::string & password)
{
    std::string output;
    const RunResult devices = RunNmcli({ "-g", "DEVICE,TYPE", "device" }, output);
    if (devices == RunResult::kNoTool)
    {
        return HostWifiStatus::kNoTool;
    }
    if (devices != RunResult::kOk)
    {
        return HostWifiStatus::kReadFailed;
    }
    const std::string device = WifiDeviceFrom(output);
    if (device.empty())
    {
        return HostWifiStatus::kNotConnected;
    }

    std::string connection;
    if (RunNmcli({ "-e", "no", "-g", "GENERAL.CONNECTION", "device", "show", device }, connection) != RunResult::kOk)
    {
        return HostWifiStatus::kReadFailed;
    }
    if (connection.empty() || connection == "--")
    {
        return HostWifiStatus::kNotConnected;
    }

    std::string fields;
    if (RunNmcli({ "-e", "no", "-g", "802-11-wireless.ssid,802-11-wireless-security.key-mgmt", "connection", "show", connection },
                 fields) != RunResult::kOk)
    {
        return HostWifiStatus::kReadFailed;
    }
    const size_t newline           = fields.find('\n');
    const std::string foundSsid    = fields.substr(0, newline);
    const std::string keyManagement = newline == std::string::npos ? "" : fields.substr(newline + 1);
    if (foundSsid.empty())
    {
        return HostWifiStatus::kNotConnected;
    }

    std::string foundPassword;
    if (keyManagement == "wpa-psk" || keyManagement == "sae")
    {
        if (RunNmcli({ "-s", "-e", "no", "-g", "802-11-wireless-security.psk", "connection", "show", connection }, foundPassword) !=
                RunResult::kOk ||
            foundPassword.empty())
        {
            Log(LogLevel::kWarning, "cannot read the password of Wi-Fi connection \"%s\" from NetworkManager", connection.c_str());
            return HostWifiStatus::kReadFailed;
        }
    }
    else if (!keyManagement.empty())
    {
        Log(LogLevel::kWarning, "Wi-Fi connection \"%s\" uses %s, which Matter devices cannot join", connection.c_str(), keyManagement.c_str());
        return HostWifiStatus::kUnsupportedSecurity;
    }

    WarnIfFiveGhz(device);
    ssid     = foundSsid;
    password = foundPassword;
    return HostWifiStatus::kOk;
}

} // namespace m2m
