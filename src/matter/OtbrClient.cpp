#include "OtbrClient.h"

#include "common/Log.h"

#include <arpa/inet.h>
#include <cctype>
#include <cerrno>
#include <cstring>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

namespace m2m {

namespace {

constexpr char kOtbrAddress[] = "127.0.0.1";
constexpr uint16_t kOtbrPort  = 8081;
constexpr time_t kTimeoutSec  = 5;

bool HttpGet(const char * request, std::string & response)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
    {
        return false;
    }

    timeval timeout = { kTimeoutSec, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));

    sockaddr_in address = {};
    address.sin_family  = AF_INET;
    address.sin_port    = htons(kOtbrPort);
    inet_pton(AF_INET, kOtbrAddress, &address.sin_addr);

    bool ok = connect(fd, reinterpret_cast<sockaddr *>(&address), sizeof(address)) == 0 &&
        send(fd, request, strlen(request), MSG_NOSIGNAL) == static_cast<ssize_t>(strlen(request));
    if (ok)
    {
        char buffer[1024];
        ssize_t count;
        while ((count = recv(fd, buffer, sizeof(buffer), 0)) > 0)
        {
            response.append(buffer, static_cast<size_t>(count));
        }
        ok = count == 0;
    }
    if (!ok)
    {
        Log(LogLevel::kWarning, "OTBR REST %s:%u: %s", kOtbrAddress, kOtbrPort, strerror(errno));
    }
    close(fd);
    return ok;
}

} // namespace

bool ReadOtbrActiveDataset(std::string & hexDataset)
{
    std::string response;
    if (!HttpGet("GET /node/dataset/active HTTP/1.0\r\nHost: localhost\r\nAccept: text/plain\r\nConnection: close\r\n\r\n", response))
    {
        return false;
    }

    const size_t bodyStart = response.find("\r\n\r\n");
    if (bodyStart == std::string::npos || response.compare(0, 12, "HTTP/1.1 200") != 0)
    {
        Log(LogLevel::kWarning, "OTBR REST: no active dataset (%s)", response.substr(0, response.find('\r')).c_str());
        return false;
    }

    hexDataset.clear();
    for (size_t i = bodyStart + 4; i < response.size(); i++)
    {
        if (isxdigit(static_cast<unsigned char>(response[i])) != 0)
        {
            hexDataset.push_back(response[i]);
        }
        else if (isspace(static_cast<unsigned char>(response[i])) == 0)
        {
            Log(LogLevel::kWarning, "OTBR REST: unexpected dataset format");
            return false;
        }
    }
    return !hexDataset.empty();
}

} // namespace m2m
