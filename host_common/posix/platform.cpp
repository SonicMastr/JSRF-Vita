// platform.h on POSIX hosts (Linux, spec M14 Task 13).
#include "platform.h"

#include <cstdlib>

#include <fcntl.h>
#include <unistd.h>

#include <cerrno>
#include <system_error>

#if defined(__linux__)
#include <sys/syscall.h>
#endif

namespace host::platform {

std::filesystem::path executable_path() {
#if defined(__linux__)
    std::error_code ec;
    const std::filesystem::path self = std::filesystem::read_symlink("/proc/self/exe", ec);
    return ec ? std::filesystem::path() : self;
#else
    return {};
#endif
}

uint32_t current_thread_id() {
#if defined(__linux__)
    return uint32_t(syscall(SYS_gettid));   // the id `top -H` and the debugger show
#else
    return 0;
#endif
}

std::filesystem::path file_path(const std::filesystem::path& file) {
    return file;
}

void exit_process_now(int code) { std::_Exit(code); }

std::optional<size_t> heap_high_water() { return std::nullopt; }

std::filesystem::path comparison_path(const std::filesystem::path& file) {
    std::error_code error;
    const auto resolved = std::filesystem::weakly_canonical(file, error);
    return error ? file.lexically_normal() : resolved;
}

FILE* open_file(const std::filesystem::path& file, const char* mode) {
    return std::fopen(file.c_str(), mode);
}

FILE* open_log_file(const std::filesystem::path& file) {
    // POSIX has no share modes: other processes can always read the file, and nothing stops a second writer.
    return std::fopen(file.c_str(), "wb");
}

namespace {

// write(2) until every byte is out or it fails; a signal may interrupt it part-way.
void write_all(int fd, const char* bytes, size_t size) {
    while (size > 0) {
        const ssize_t n = ::write(fd, bytes, size);
        if (n < 0) {
            if (errno == EINTR) continue;
            return;
        }
        bytes += n;
        size -= size_t(n);
    }
}

}  // namespace

void write_to_stderr(const char* bytes, size_t size) {
    write_all(STDERR_FILENO, bytes, size);
}

void write_to_file(FILE* file, const char* bytes, size_t size) {
    write_all(fileno(file), bytes, size);
}

}  // namespace host::platform
