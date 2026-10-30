#include "Log.h"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <sys/time.h>

namespace m2m {

namespace {

LogLevel sLevel = LogLevel::kInfo;
FILE * sOutput  = nullptr;

const char * LevelTag(LogLevel level)
{
    switch (level)
    {
    case LogLevel::kError:
        return "E";
    case LogLevel::kWarning:
        return "W";
    case LogLevel::kInfo:
        return "I";
    case LogLevel::kDebug:
        return "D";
    }
    return "?";
}

} // namespace

bool ParseLogLevel(const char * name, LogLevel & level)
{
    // critical、verbose 是 python-matter-server / matterjs-server 的级别名。
    if (strcmp(name, "critical") == 0 || strcmp(name, "error") == 0)
    {
        level = LogLevel::kError;
    }
    else if (strcmp(name, "warning") == 0)
    {
        level = LogLevel::kWarning;
    }
    else if (strcmp(name, "info") == 0)
    {
        level = LogLevel::kInfo;
    }
    else if (strcmp(name, "debug") == 0 || strcmp(name, "verbose") == 0)
    {
        level = LogLevel::kDebug;
    }
    else
    {
        return false;
    }
    return true;
}

bool LogInit(LogLevel level, const char * file)
{
    sLevel = level;
    if (file != nullptr)
    {
        sOutput = fopen(file, "a");
        if (sOutput == nullptr)
        {
            fprintf(stderr, "cannot open log file %s: %s\n", file, strerror(errno));
            return false;
        }
    }
    return true;
}

void LogWriteV(const char * levelTag, const char * module, const char * format, va_list args)
{
    char message[2048];
    vsnprintf(message, sizeof(message), format, args);

    timeval now;
    gettimeofday(&now, nullptr);
    tm local;
    localtime_r(&now.tv_sec, &local);
    char timestamp[32];
    strftime(timestamp, sizeof(timestamp), "%F %T", &local);

    FILE * output = sOutput != nullptr ? sOutput : stderr;
    // 单次 fprintf 对 FILE 加锁,多线程下一行不会被打断。
    fprintf(output, "%s.%03d %s [%s] %s\n", timestamp, static_cast<int>(now.tv_usec / 1000), levelTag, module, message);
    fflush(output);
}

void Log(LogLevel level, const char * format, ...)
{
    if (level > sLevel)
    {
        return;
    }
    va_list args;
    va_start(args, format);
    LogWriteV(LevelTag(level), "M2M", format, args);
    va_end(args);
}

} // namespace m2m
