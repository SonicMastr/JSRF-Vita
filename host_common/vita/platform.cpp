// Shared host services on the Vita (M15-D3); prototypes from VitaSDK's threadmgr and newlib headers.
#include "platform.h"

#include <cstdlib>

#include <psp2/kernel/threadmgr.h>
#include <unistd.h>

#include "common/vita_path.h"

namespace host::platform {

std::filesystem::path executable_path() {
    // Keep a slash after the device prefix so std::filesystem::parent_path() yields app0: for the symbols (M15-D3).
    return "app0:/eboot.bin";
}

std::filesystem::path file_path(const std::filesystem::path& file) {
    return xplat::vita_path(file.generic_string());
}

void exit_process_now(int code) { std::_Exit(code); }

std::optional<size_t> heap_high_water() { return std::nullopt; }

std::filesystem::path comparison_path(const std::filesystem::path& file) {
    return xplat::vita_path_identity(file.generic_string());
}

uint32_t current_thread_id() {
    return uint32_t(sceKernelGetThreadId());
}

FILE* open_file(const std::filesystem::path& file, const char* mode) {
    return std::fopen(file_path(file).string().c_str(), mode);
}

FILE* open_log_file(const std::filesystem::path& file) {
    FILE* log = open_file(file, "wb");
    // No public exception-handler API in VitaSDK's psp2 headers (M15-D9); each completed line must survive a fault.
    if (log) std::setvbuf(log, nullptr, _IOLBF, 0);
    return log;
}

namespace {

void write_all(int fd, const char* bytes, size_t size) {
    while (size > 0) {
        // Newlib's descriptor is not a SceUID: write translates it before sceIoWrite (Vita notes §4).
        const ssize_t written = ::write(fd, bytes, size);
        if (written <= 0) return;
        bytes += written;
        size -= size_t(written);
    }
}

}  // namespace

void write_to_stderr(const char* bytes, size_t size) {
    write_all(2, bytes, size);
}

void write_to_file(FILE* file, const char* bytes, size_t size) {
    // Crash writes bypass newlib's buffers; log::write_crash mirrors its message to this descriptor and stderr.
    write_all(::fileno(file), bytes, size);
}

}  // namespace host::platform
