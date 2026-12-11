#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#include <cstdarg>
#include <mutex>
#include <string>
#include <share.h>
#include "log.h"

static FILE* g_log;
static std::mutex g_logLock;

void LogOpen(const wchar_t* folder)
{
    std::lock_guard<std::mutex> lk(g_logLock);
    if (g_log) return;
    std::wstring p = std::wstring(folder) + L"\\spotify-radio.log";
    g_log = _wfsopen(p.c_str(), L"a", _SH_DENYNO);
}

void Log(const char* fmt, ...)
{
    char buf[1024];
    SYSTEMTIME t; GetLocalTime(&t);
    int n = snprintf(buf, sizeof buf, "%02d:%02d:%02d.%03d ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    va_list a; va_start(a, fmt);
    vsnprintf(buf + n, sizeof buf - n, fmt, a);
    va_end(a);
    std::lock_guard<std::mutex> lk(g_logLock);
    OutputDebugStringA(buf); OutputDebugStringA("\n");
    if (g_log) { fputs(buf, g_log); fputc('\n', g_log); fflush(g_log); }
}
