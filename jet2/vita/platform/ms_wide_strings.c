// The Microsoft C library's wide-string functions with the Xbox's 16-bit wchar_t. newlib has functions of these
// names with a 32-bit wchar_t, which SDL calls, so the game's prelude (jet2/vita/prelude.h) renames them jet2_*,
// here as in every game unit: this file is compiled with the game's flags (-fshort-wchar and the prelude).
#include <limits.h>
#include <stdarg.h>
#include <stddef.h>

#include "unimplemented.h"

_Static_assert(sizeof(wchar_t) == 2, "compile with -fshort-wchar");

size_t wcslen(const wchar_t *string) {
    size_t length = 0;
    while (string[length] != 0) ++length;
    return length;
}

wchar_t *wcscpy(wchar_t *destination, const wchar_t *source) {
    size_t i = 0;
    do {
        destination[i] = source[i];
    } while (source[i++] != 0);
    return destination;
}

wchar_t *wcsncpy(wchar_t *destination, const wchar_t *source, size_t count) {
    size_t i = 0;
    for (; i < count && source[i] != 0; ++i) destination[i] = source[i];
    for (; i < count; ++i) destination[i] = 0;
    return destination;
}

wchar_t *wcscat(wchar_t *destination, const wchar_t *source) {
    wcscpy(destination + wcslen(destination), source);
    return destination;
}

int wcscmp(const wchar_t *left, const wchar_t *right) {
    while (*left != 0 && *left == *right) {
        ++left;
        ++right;
    }
    return (int)*left - (int)*right;
}

// The C locale's folding: ASCII letters only, as the XDK's library without setlocale.
static int lower_ascii(wchar_t c) {
    return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c;
}

int _wcsicmp(const wchar_t *left, const wchar_t *right) {
    while (*left != 0 && lower_ascii(*left) == lower_ascii(*right)) {
        ++left;
        ++right;
    }
    return lower_ascii(*left) - lower_ascii(*right);
}

wchar_t *wcsstr(const wchar_t *string, const wchar_t *part) {
    if (*part == 0) return (wchar_t *)string;
    for (; *string != 0; ++string) {
        size_t i = 0;
        while (part[i] != 0 && string[i] == part[i]) ++i;
        if (part[i] == 0) return (wchar_t *)string;
    }
    return NULL;
}

// Where formatted characters go: at most `count` are stored; `length` counts all of them.
struct wide_output {
    wchar_t *buffer;
    size_t count;
    size_t length;
};

static void put(struct wide_output *output, wchar_t c) {
    if (output->length < output->count) output->buffer[output->length] = c;
    ++output->length;
}

// The conversions XAPI's formats use: %lc and %ls (xapiinit.c's title metadata, xsaveapi.c's save metadata). Flags,
// widths and every other conversion stop the run.
static void format_wide(struct wide_output *output, const wchar_t *format, va_list arguments) {
    while (*format != 0) {
        if (*format != '%') {
            put(output, *format++);
            continue;
        }
        if (format[1] == 'l' && format[2] == 'c') {
            put(output, (wchar_t)va_arg(arguments, int));   // a wchar_t is promoted to int
        } else if (format[1] == 'l' && format[2] == 's') {
            const wchar_t *text = va_arg(arguments, const wchar_t *);
            while (*text != 0) put(output, *text++);
        } else {
            jet2_unimplemented("a wide printf conversion other than %lc or %ls");
        }
        format += 3;
    }
}

// Microsoft's contract: the terminator is written only when the result is shorter than `count`, and a longer result
// returns -1.
int _snwprintf(wchar_t *buffer, unsigned int count, const wchar_t *format, ...) {
    struct wide_output output = {buffer, count, 0};
    va_list arguments;
    va_start(arguments, format);
    format_wide(&output, format, arguments);
    va_end(arguments);
    if (output.length < count) buffer[output.length] = 0;
    return output.length > count ? -1 : (int)output.length;
}

// The XDK's old vswprintf: no length argument (kthunks.c wvsprintfW).
int vswprintf(wchar_t *buffer, const wchar_t *format, va_list arguments) {
    struct wide_output output = {buffer, UINT_MAX, 0};
    format_wide(&output, format, arguments);
    buffer[output.length] = 0;
    return (int)output.length;
}
