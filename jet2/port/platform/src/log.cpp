// The log. A line is kept in memory and a low-priority thread writes it, so a slow memory card never stalls a game
// thread; log_flush (and fatal) write at once. What is logged is handed to the system before the writer returns, so
// it survives a crash of the program.
#include <jet2_platform.h>
#include <windows.h>

#include <stdio.h>

#include <memory>
#include <string>

#include "log.h"
#include "open_file.h"
#include "os.h"
#include "os_files.h"
#include "threads.h"

namespace jet2 {
namespace {

// Kept at most while no file is open.
constexpr size_t kEarlyBytes = 256 * 1024;

struct Log {
    os::Mutex* pending_mutex = os::mutex_create();  // guards pending and writer_started
    os::Mutex* file_mutex = os::mutex_create();     // guards file and offset; taken before pending_mutex
    os::Signal* work = os::signal_create();
    std::string pending;
    bool writer_started = false;
    std::unique_ptr<OpenFile> file;
    uint64_t offset = 0;
};

Log& state() {
    static Log* log = new Log;
    return *log;
}

// Moves what is pending to the file; file_mutex is held.
void write_pending(Log& log) {
    if (!log.file) return;
    std::string lines;
    os::mutex_lock(log.pending_mutex);
    lines.swap(log.pending);
    os::mutex_unlock(log.pending_mutex);
    if (lines.empty()) return;
    const long long written = log.file->write(lines.data(), lines.size(), log.offset);
    if (written > 0) log.offset += (uint64_t)written;
}

DWORD writer(void*) {
    Log& log = state();
    for (;;) {
        os::signal_wait(log.work, os::kForever);
        log_flush();
    }
}

void append(const char* text) {
    Log& log = state();
    const uint64_t ms = os::monotonic_us() / 1000;
    char time[32];
    snprintf(time, sizeof time, "[%u.%03u] ", (unsigned)(ms / 1000), (unsigned)(ms % 1000));
    os::mutex_lock(log.pending_mutex);
    if (log.pending.size() < kEarlyBytes) {
        log.pending += time;
        log.pending += text;
        if (log.pending.back() != '\n') log.pending += '\n';
    }
    const bool wake = log.writer_started;
    os::mutex_unlock(log.pending_mutex);
    if (wake) os::signal_post(log.work);
}

}  // namespace

void log_open(const char* path) {
    Log& log = state();
    os::FileError error;
    const int file = os::file_open(path, os::kFileWrite | os::kFileCreate | os::kFileTruncate, &error);
    os::mutex_lock(log.file_mutex);
    log.file.reset(file >= 0 ? new OpenFile(file, path, os::kFileWrite) : nullptr);
    log.offset = 0;
    write_pending(log);
    os::mutex_unlock(log.file_mutex);

    os::mutex_lock(log.pending_mutex);
    const bool start = !log.writer_started;
    log.writer_started = true;
    os::mutex_unlock(log.pending_mutex);
    if (start) CloseHandle(start_thread(Role::LogWriter, writer, nullptr));
}

bool log_is_open() {
    Log& log = state();
    os::mutex_lock(log.file_mutex);
    const bool open = log.file != nullptr;
    os::mutex_unlock(log.file_mutex);
    return open;
}

void log_line(const char* format, ...) {
    char text[1024];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(text, sizeof text, format, arguments);
    va_end(arguments);
    append(text);
}

void log_flush() {
    Log& log = state();
    os::mutex_lock(log.file_mutex);
    write_pending(log);
    os::mutex_unlock(log.file_mutex);
}

void log_close() {
    Log& log = state();
    os::mutex_lock(log.file_mutex);
    write_pending(log);
    if (log.file) log.file->sync();
    log.file.reset();
    os::mutex_unlock(log.file_mutex);
}

}  // namespace jet2

extern "C" void OutputDebugStringA(const char* text) {
    if (text) jet2::log_line("%s", text);
}
