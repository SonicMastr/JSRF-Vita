#include "common/printf_c99.h"

#include <cstdlib>
#include <cstring>

namespace xplat::detail {

namespace {

// What may stand between a conversion's '%' and its length modifier (C99 7.19.6.1): the flags "-+ #0", POSIX's
// grouping flag "'", a field width and a precision, each digits or "*", and a position's "n$".
bool is_flag_width_or_precision(char c) { return c != '\0' && std::strchr("-+ #0'123456789.*$", c) != nullptr; }
// The length modifiers newlib reads without C99 formats (vfprintf.c): h, l, ll, L and GNU's q.
bool is_supported_length(char c) { return c != '\0' && std::strchr("hlLq", c) != nullptr; }

}  // namespace

C99Rewrite rewrite_c99_format(const char* format, char* out, size_t capacity, const C99Lengths& lengths) {
    C99Rewrite result;
    // Writes one character, while it fits in front of the terminating NUL; the length counts it either way.
    const auto put = [&](char c) {
        if (out && result.length + 1 < capacity) out[result.length] = c;
        ++result.length;
    };
    const auto put_text = [&](const char* text) {
        while (*text) put(*text++);
    };
    for (const char* p = format; *p != '\0';) {
        if (*p != '%') {
            put(*p++);
            continue;
        }
        put(*p++);
        while (is_flag_width_or_precision(*p)) put(*p++);
        if (*p == 'z' || *p == 'j' || *p == 't') {
            put_text(*p == 'z' ? lengths.z : *p == 'j' ? lengths.j : lengths.t);
            result.changed = true;
            ++p;
        } else {
            while (is_supported_length(*p)) put(*p++);
        }
        if (*p == 'F') {
            put('f');
            result.changed = true;
            ++p;
        } else if (*p != '\0') {
            put(*p++);   // the conversion, or the second '%' of "%%"
        }
    }
    if (out && capacity != 0) out[result.length < capacity ? result.length : capacity - 1] = '\0';
    return result;
}

C99Format::C99Format(const char* format, const C99Lengths& lengths) : text_(format) {
    if (!format) return;
    const C99Rewrite measured = rewrite_c99_format(format, nullptr, 0, lengths);
    if (!measured.changed) return;
    char* out = inline_;
    if (measured.length >= kInlineBytes) {
        heap_ = static_cast<char*>(std::malloc(measured.length + 1));
        if (!heap_) {
            text_ = nullptr;
            out_of_memory_ = true;
            return;
        }
        out = heap_;
    }
    rewrite_c99_format(format, out, measured.length + 1, lengths);
    text_ = out;
}

C99Format::~C99Format() { std::free(heap_); }

}  // namespace xplat::detail
