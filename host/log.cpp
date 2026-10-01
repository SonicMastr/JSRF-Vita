#include "log.h"

#include <windows.h>

#include <io.h>
#include <share.h>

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
    // _wfsopen with _SH_DENYWR: other processes may still read the log while jsrf.exe runs (e.g. tail it),
    // but nobody else can write it. _wfopen_s would open it with no sharing at all. The wide variant keeps
    // non-ASCII paths working. "wb" truncates, and binary mode stops
    // the CRT turning the newline we append into CR LF.
    g_file = _wfsopen(file.c_str(), L"wb", _SH_DENYWR);
    if (!g_file) {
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
    // Flush warnings and errors immediately so the most important lines survive a crash path that
    // bypasses the exception filter (e.g. TerminateProcess, a stack overflow).
    if (level >= Level::Warn) {
        std::fflush(stderr);
        if (g_file) std::fflush(g_file);
    }
}

void write_crash(const char* fmt, ...) {
    // No heap and no std::string here: the process may be crashing because the heap is corrupt.
    char msg[512];
    va_list ap;
    va_start(ap, fmt);
    const int formatted = std::vsnprintf(msg, sizeof msg, fmt, ap);  // truncates (and NUL-terminates) if too long
    va_end(ap);
    // A negative result means formatting failed (e.g. a %ls argument that cannot be converted), and the
    // buffer contents are then unspecified. Log the raw format string instead of using it.
    if (formatted < 0) std::snprintf(msg, sizeof msg, "(crash message could not be formatted: %s)", fmt);

    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - g_start);
    char line[640];
    // Same layout as format_line(), duplicated because format_line returns a std::string.
    int len = std::snprintf(line, sizeof line, "[%llu][%u] ERROR: %s\n", static_cast<unsigned long long>(ms.count()),
                            GetCurrentThreadId(), msg);
    if (len <= 0) return;
    if (len >= int(sizeof line)) len = int(sizeof line) - 1;

    // try_lock: the crashing thread might itself hold g_mutex (fault inside write()), and blocking on it
    // would deadlock. If we cannot take it we write without it. Only the crash lines are guaranteed in
    // that case: Debug/Info lines still sitting in the CRT buffer may appear after them, or be lost.
    // This relies on MSVC STL behaviour - try_lock on a non-recursive std::mutex the calling thread
    // already owns returns false instead of deadlocking - which the standard leaves undefined.
    std::unique_lock lock(g_mutex, std::try_to_lock);
    if (lock.owns_lock() && g_file) std::fflush(g_file);  // keep earlier buffered lines ahead of ours

    DWORD written = 0;
    WriteFile(GetStdHandle(STD_ERROR_HANDLE), line, DWORD(len), &written, nullptr);
    if (g_file) {
        // Bypass the CRT buffer: write straight to the file's OS handle.
        WriteFile(reinterpret_cast<HANDLE>(_get_osfhandle(_fileno(g_file))), line, DWORD(len), &written, nullptr);
    }
}

void flush() {
    std::lock_guard lock(g_mutex);
    std::fflush(stderr);
    if (g_file) std::fflush(g_file);
}

}  // namespace host::log
