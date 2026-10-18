#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace host::log {

enum class Level { Debug, Info, Warn, Error };

// Opens (truncates) the log file. Every line is also written to stderr.
bool init(const std::filesystem::path& file, std::string& err);
// printf-style; writes one line. Thread-safe. GCC and Clang check every call's arguments against its format: on the Vita
// an argument of another size than its conversion reads shifts every later one (newlib's printf, 32-bit varargs).
#if defined(__GNUC__)
__attribute__((format(printf, 2, 3)))
#endif
void write(Level level, const char* fmt, ...);
void flush();
// Crash-path variant of write(), always Error level, for the unhandled-exception filter. It must not
// allocate or block on a lock the crashing thread may already hold. Formats into a fixed stack buffer
// (output is truncated at ~500 chars) and writes straight to the OS handles.
#if defined(__GNUC__)
__attribute__((format(printf, 1, 2)))
#endif
void write_crash(const char* fmt, ...);
// "[<ms since start>][<thread id>] <LEVEL>: <msg>"
std::string format_line(uint64_t ms, uint32_t tid, Level level, std::string_view msg);

}  // namespace host::log
