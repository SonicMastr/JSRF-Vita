// What Microsoft's C library has and newlib's has not, or under another name.
#pragma once

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <wchar.h>

#define _stricmp strcasecmp
#define _strnicmp strncasecmp

// The environment's variables (host/inputlog.cpp writes the JSRF_ ones into a recording).
#ifdef __cplusplus
extern "C"
#endif
char** environ;
#define _environ environ

#ifdef __cplusplus
#include <string>
// Where a path the host writes is on this device (UTF-8, forward slashes, drive letters mapped).
std::string HostNativePath(const wchar_t* path);
// The executable as the port is configured (GetModuleFileNameW answers with it, in backslashes). Nothing calls it,
// but Jet2's host/native.h names it in an inline function, so png.cpp needs the declaration.
std::string HostRealExecutable(void);
FILE* _wfopen(const wchar_t* path, const wchar_t* mode);

// Microsoft's checked forms, for an array: its size is known.
template <size_t N>
int swprintf_s(wchar_t (&out)[N], const wchar_t* format, ...) {
    va_list arguments;
    va_start(arguments, format);
    int n = vswprintf(out, N, format, arguments);
    va_end(arguments);
    return n;
}
template <size_t N>
int wcscat_s(wchar_t (&out)[N], const wchar_t* text) {
    size_t at = wcslen(out);
    if (at + wcslen(text) + 1 > N) {
        out[0] = 0;
        return 34;  // ERANGE
    }
    wcscpy(out + at, text);
    return 0;
}
template <size_t N>
int wcsncpy_s(wchar_t (&out)[N], const wchar_t* text, size_t most) {
    size_t n = wcsnlen(text, most);
    if (n >= N) n = N - 1;
    memcpy(out, text, n * sizeof(wchar_t));
    out[n] = 0;
    return 0;
}
#endif
