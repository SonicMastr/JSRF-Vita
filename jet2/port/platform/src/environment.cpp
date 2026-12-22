// The environment, the program's own path (the host finds its folders from it) and the C runtime's wide-path calls.
#include <windows.h>

#include <stdlib.h>

#include <algorithm>
#include <string>

#include "paths.h"
#include "text.h"
#include "trace.h"

namespace {

// The program's path, as if it were jet2.exe in the base folder.
std::string program_path() { return jet2::roots().base + "/jet2.exe"; }

std::string backslashes(std::string path) {
    std::replace(path.begin(), path.end(), '/', '\\');
    return path;
}

// Copies text into a buffer as GetModuleFileName does: cut to fit, returning the capacity when it did not.
template <class Char>
DWORD give_path(const std::basic_string<Char>& text, Char* out, DWORD capacity) {
    if (capacity == 0) return 0;
    const size_t length = std::min<size_t>(text.size(), capacity - 1);
    std::copy_n(text.data(), length, out);
    out[length] = 0;
    if (length < text.size()) {
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return capacity;
    }
    return (DWORD)length;
}

// As GetEnvironmentVariable: the length, or the room needed (terminator included) when it does not fit.
template <class Char>
DWORD give_value(const std::basic_string<Char>& value, Char* out, DWORD capacity) {
    if (value.size() + 1 > capacity) return (DWORD)value.size() + 1;
    std::copy_n(value.c_str(), value.size() + 1, out);
    return (DWORD)value.size();
}

const char* value_of(const char* name) {
    const char* value = getenv(name);
    if (!value) SetLastError(ERROR_ENVVAR_NOT_FOUND);
    return value;
}

}  // namespace

std::string HostNativePath(const wchar_t* path) { return jet2::find_path(jet2::to_utf8(path)); }

std::string HostRealExecutable() { return program_path(); }

FILE* _wfopen(const wchar_t* path, const wchar_t* mode) {
    const std::string how = jet2::to_utf8(mode);
    const std::string native = HostNativePath(path);
    FILE* file = fopen(native.c_str(), how.c_str());
    if (!file) jet2::trace_failed_open(native.c_str(), "fopen");
    if (file && how.find_first_of("wa+") != std::string::npos) jet2::forget_listings();
    return file;
}

extern "C" {

DWORD GetModuleFileNameA(HMODULE, char* out, DWORD capacity) {
    return give_path(backslashes(program_path()), out, capacity);
}

DWORD GetModuleFileNameW(HMODULE, wchar_t* out, DWORD capacity) {
    return give_path(jet2::to_wide(backslashes(program_path()).c_str()), out, capacity);
}

DWORD GetTempPathW(DWORD capacity, wchar_t* out) {
    return give_value(jet2::to_wide(backslashes(jet2::roots().base + "/temp/").c_str()), out, capacity);
}

DWORD GetEnvironmentVariableA(const char* name, char* out, DWORD capacity) {
    const char* value = value_of(name);
    return value ? give_value(std::string(value), out, capacity) : 0;
}

DWORD GetEnvironmentVariableW(const wchar_t* name, wchar_t* out, DWORD capacity) {
    const char* value = value_of(jet2::to_utf8(name).c_str());
    return value ? give_value(jet2::to_wide(value), out, capacity) : 0;
}

BOOL SetEnvironmentVariableA(const char* name, const char* value) {
    const int result = value ? setenv(name, value, 1) : unsetenv(name);
    return result == 0 ? TRUE : FALSE;
}

BOOL SetEnvironmentVariableW(const wchar_t* name, const wchar_t* value) {
    return SetEnvironmentVariableA(jet2::to_utf8(name).c_str(), value ? jet2::to_utf8(value).c_str() : nullptr);
}

}  // extern "C"
