#include "log.h"

#include <windows.h>

#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <mutex>

namespace host::log {
namespace {

std::mutex g_mutex;  // guards g_file and keeps lines from different threads from interleaving
FILE* g_file = nullptr;
// Timestamps in the log are milliseconds since this process initialised the logger module.
const auto g_start = std::chrono::steady_clock::now();

const char* level_name(Level l) {
    switch (l) {
        case Level::Debug: return "DEBUG";
        case Level::Info: return "INFO";
        case Level::Warn: return "WARN";
        case Level::Error: return "ERROR";
    }
    return "?";
}

}  // namespace

std::string format_line(uint64_t ms, uint32_t tid, Level level, std::string_view msg) {
    char prefix[64];
    std::snprintf(prefix, sizeof prefix, "[%llu][%u] %s: ", static_cast<unsigned long long>(ms), tid,
                  level_name(level));
    return std::string(prefix).append(msg);
}

bool init(const std::filesystem::path& file, std::string& err) {
    std::lock_guard lock(g_mutex);
    if (g_file) std::fclose(g_file);
    // _wfopen_s rather than _wfopen: the latter raises C4996 under MSVC, and the path is a wide string.
    // "wb" truncates, and binary mode keeps the '\n' we append from becoming "\r\n".
    g_file = nullptr;
    if (_wfopen_s(&g_file, file.c_str(), L"wb") != 0 || !g_file) {
        g_file = nullptr;
        err = "cannot open log file " + file.string();
        return false;
    }
    return true;
}

void write(Level level, const char* fmt, ...) {
    // vsnprintf consumes its va_list, so format twice: once to measure, once to fill the buffer.
    va_list ap;
    va_start(ap, fmt);
    va_list ap2;
    va_copy(ap2, ap);
    const int n = std::vsnprintf(nullptr, 0, fmt, ap);
    std::string msg(n > 0 ? size_t(n) : 0, '\0');
    if (n > 0) std::vsnprintf(msg.data(), msg.size() + 1, fmt, ap2);
    va_end(ap2);
    va_end(ap);
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - g_start);
    const std::string line = format_line(uint64_t(ms.count()), GetCurrentThreadId(), level, msg) + "\n";
    std::lock_guard lock(g_mutex);
    std::fputs(line.c_str(), stderr);
    if (g_file) std::fputs(line.c_str(), g_file);
}

void flush() {
    std::lock_guard lock(g_mutex);
    std::fflush(stderr);
    if (g_file) std::fflush(g_file);
}

}  // namespace host::log
