#include "StoragePaths.h"

#include "common/Log.h"

#include <cerrno>
#include <cstring>
#include <sys/stat.h>

namespace {

std::string sKvsPath;
std::string sFactoryPath;
std::string sConfigPath;
std::string sCountersPath;

bool MakeDirectories(const std::string & path)
{
    for (size_t slash = path.find('/', 1); slash != std::string::npos; slash = path.find('/', slash + 1))
    {
        if (mkdir(path.substr(0, slash).c_str(), 0755) != 0 && errno != EEXIST)
        {
            return false;
        }
    }
    // 目录里有 Fabric 根密钥,新建时只给属主。
    return mkdir(path.c_str(), 0700) == 0 || errno == EEXIST;
}

} // namespace

const char * Matter2MqttKvsPath()
{
    return sKvsPath.c_str();
}

const char * Matter2MqttFactoryPath()
{
    return sFactoryPath.c_str();
}

const char * Matter2MqttConfigPath()
{
    return sConfigPath.c_str();
}

const char * Matter2MqttCountersPath()
{
    return sCountersPath.c_str();
}

namespace m2m {

bool InitStorageDirectory(const std::string & directory)
{
    if (!MakeDirectories(directory))
    {
        Log(LogLevel::kError, "cannot create storage directory %s: %s", directory.c_str(), strerror(errno));
        return false;
    }

    struct stat info;
    if (stat(directory.c_str(), &info) != 0 || !S_ISDIR(info.st_mode))
    {
        Log(LogLevel::kError, "storage path %s is not a directory", directory.c_str());
        return false;
    }
    if ((info.st_mode & (S_IRWXG | S_IRWXO)) != 0)
    {
        Log(LogLevel::kWarning, "storage directory %s is accessible by group or others; it holds the Fabric root key",
            directory.c_str());
    }

    sKvsPath      = directory + "/chip_kvs";
    sFactoryPath  = directory + "/chip_factory.ini";
    sConfigPath   = directory + "/chip_config.ini";
    sCountersPath = directory + "/chip_counters.ini";
    return true;
}

} // namespace m2m
