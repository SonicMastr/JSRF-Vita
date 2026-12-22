// Code page conversions. Every code page (CP_ACP too) is taken as UTF-8: the host passes its own ASCII and UTF-8 names.
#include "text.h"

#include <windows.h>

namespace jet2 {
namespace {

void put_utf8(std::string& out, uint32_t c) {
    if (c < 0x80) {
        out += (char)c;
    } else if (c < 0x800) {
        out += (char)(0xc0 | c >> 6);
        out += (char)(0x80 | (c & 0x3f));
    } else if (c < 0x10000) {
        out += (char)(0xe0 | c >> 12);
        out += (char)(0x80 | (c >> 6 & 0x3f));
        out += (char)(0x80 | (c & 0x3f));
    } else {
        out += (char)(0xf0 | c >> 18);
        out += (char)(0x80 | (c >> 12 & 0x3f));
        out += (char)(0x80 | (c >> 6 & 0x3f));
        out += (char)(0x80 | (c & 0x3f));
    }
}

void put_wide(std::wstring& out, uint32_t c) {
    if (sizeof(wchar_t) == 2 && c >= 0x10000) {
        c -= 0x10000;
        out += (wchar_t)(0xd800 | c >> 10);
        out += (wchar_t)(0xdc00 | (c & 0x3ff));
    } else {
        out += (wchar_t)c;
    }
}

}  // namespace

std::string to_utf8(const wchar_t* text, size_t length) {
    std::string out;
    out.reserve(length);
    for (size_t i = 0; i < length; ++i) {
        uint32_t c = (uint32_t)text[i];
        if (sizeof(wchar_t) == 2 && c >= 0xd800 && c < 0xdc00 && i + 1 < length &&
            ((uint32_t)text[i + 1] & 0xfc00) == 0xdc00) {
            c = 0x10000 + ((c - 0xd800) << 10) + ((uint32_t)text[++i] - 0xdc00);
        }
        put_utf8(out, c);
    }
    return out;
}

std::string to_utf8(const wchar_t* text) {
    size_t length = 0;
    while (text[length]) ++length;  // not wcslen: that is the library's 32-bit one
    return to_utf8(text, length);
}

std::wstring to_wide(const char* text, size_t length) {
    std::wstring out;
    out.reserve(length);
    for (size_t i = 0; i < length;) {
        const unsigned char first = (unsigned char)text[i];
        const int more = first < 0x80 ? 0 : first >> 5 == 6 ? 1 : first >> 4 == 14 ? 2 : first >> 3 == 30 ? 3 : -1;
        if (more < 0 || i + more >= length) {
            put_wide(out, first);  // not UTF-8: the byte itself
            ++i;
            continue;
        }
        uint32_t c = more == 0 ? first : first & (0x3f >> more);
        for (int j = 1; j <= more; ++j) c = c << 6 | ((unsigned char)text[i + j] & 0x3f);
        put_wide(out, c);
        i += more + 1;
    }
    return out;
}

std::wstring to_wide(const char* text) { return to_wide(text, strlen(text)); }

}  // namespace jet2

namespace {

// Copies the converted text out as the Win32 functions do: capacity 0 asks for the size.
template <class Char>
int give(const std::basic_string<Char>& text, Char* out, int capacity) {
    if (capacity == 0) return (int)text.size();
    if ((int)text.size() > capacity) {
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return 0;
    }
    memcpy(out, text.data(), text.size() * sizeof(Char));
    return (int)text.size();
}

}  // namespace

extern "C" {

int WideCharToMultiByte(UINT, DWORD, const wchar_t* text, int length, char* out, int capacity, const char*, BOOL*) {
    size_t count = 0;
    if (length < 0) {
        while (text[count]) ++count;
        ++count;  // the terminator is converted too
    } else {
        count = (size_t)length;
    }
    return give(jet2::to_utf8(text, count), out, capacity);
}

int MultiByteToWideChar(UINT, DWORD, const char* text, int length, wchar_t* out, int capacity) {
    const size_t count = length < 0 ? strlen(text) + 1 : (size_t)length;
    return give(jet2::to_wide(text, count), out, capacity);
}

}  // extern "C"
