// The host's OS services on Windows (platform.h).
#include "platform.h"

#if defined(_DEBUG)
#include <crtdbg.h>
#endif

#include <windows.h>

#include <io.h>
#include <share.h>

namespace host::platform {

std::filesystem::path executable_path() {
    wchar_t path[MAX_PATH * 4];
    const DWORD length = GetModuleFileNameW(nullptr, path, DWORD(sizeof path / sizeof path[0]));
    // 0 is a failure, and a full buffer means the path was cut short.
    if (length == 0 || length >= sizeof path / sizeof path[0]) return {};
    return std::filesystem::path(std::wstring(path, length));
}

void exit_process_now(int code) {
    TerminateProcess(GetCurrentProcess(), UINT(code));
    for (;;) Sleep(INFINITE);   // not reached: TerminateProcess on the current process does not return
}

uint32_t current_thread_id() {
    return GetCurrentThreadId();
}

std::filesystem::path file_path(const std::filesystem::path& file) {
    return file;
}

std::optional<size_t> heap_high_water() {
#if defined(_DEBUG)
    _CrtMemState state{};
    _CrtMemCheckpoint(&state);
    return state.lHighWaterCount;
#else
    return std::nullopt;
#endif
}

std::filesystem::path comparison_path(const std::filesystem::path& file) {
    std::error_code error;
    const auto resolved = std::filesystem::weakly_canonical(file, error);
    return error ? file.lexically_normal() : resolved;
}

FILE* open_file(const std::filesystem::path& file, const char* mode) {
    wchar_t wide_mode[8] = {};
    for (size_t i = 0; mode[i] && i + 1 < sizeof wide_mode / sizeof wide_mode[0]; ++i) wide_mode[i] = wchar_t(mode[i]);
    FILE* f = nullptr;
    return _wfopen_s(&f, file.c_str(), wide_mode) == 0 ? f : nullptr;
}

FILE* open_log_file(const std::filesystem::path& file) {
    // _wfsopen with _SH_DENYWR: other processes may still read the log while jsrf.exe runs (e.g. tail it),
    // but nobody else can write it. _wfopen_s would open it with no sharing at all. The wide variant keeps
    // non-ASCII paths working. "wb" truncates, and binary mode stops
    // the CRT turning the newline we append into CR LF.
    return _wfsopen(file.c_str(), L"wb", _SH_DENYWR);
}

void write_to_stderr(const char* bytes, size_t size) {
    DWORD written = 0;
    WriteFile(GetStdHandle(STD_ERROR_HANDLE), bytes, DWORD(size), &written, nullptr);
}

void write_to_file(FILE* file, const char* bytes, size_t size) {
    // Bypass the CRT buffer: write straight to the file's OS handle.
    DWORD written = 0;
    WriteFile(reinterpret_cast<HANDLE>(_get_osfhandle(_fileno(file))), bytes, DWORD(size), &written, nullptr);
}

}  // namespace host::platform
