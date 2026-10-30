#pragma once

#include <cstdarg>

namespace m2m {

enum class LogLevel
{
    kError,
    kWarning,
    kInfo,
    kDebug,
};

bool ParseLogLevel(const char * name, LogLevel & level);

// file 为 nullptr 时输出到 stderr。
bool LogInit(LogLevel level, const char * file);

void Log(LogLevel level, const char * format, ...) __attribute__((format(printf, 2, 3)));

// 不经过 LogInit 的级别过滤,给已有自己过滤机制的来源(CHIP SDK)用。
void LogWriteV(const char * levelTag, const char * module, const char * format, va_list args)
    __attribute__((format(printf, 3, 0)));

} // namespace m2m
