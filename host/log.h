#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace host::log {

enum class Level { Debug, Info, Warn, Error };

// Opens (truncates) the log file. Every line is also written to stderr.
bool init(const std::filesystem::path& file, std::string& err);
// printf-style; writes one line. Thread-safe.
void write(Level level, const char* fmt, ...);
void flush();
// Crash-path variant of write(), always Error level, for the unhandled-exception filter. It must not
// allocate or block on a lock the crashing thread may already hold. Formats into a fixed stack buffer
// (output is truncated at ~500 chars) and writes straight to the OS handles.
void write_crash(const char* fmt, ...);
// "[<ms since start>][<thread id>] <LEVEL>: <msg>"
std::string format_line(uint64_t ms, uint32_t tid, Level level, std::string_view msg);

}  // namespace host::log
