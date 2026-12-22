// The Microsoft C library's narrow string functions the decompiled XAPI calls, over newlib.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "unimplemented.h"

// Microsoft's contract, not C99's: at most `count` characters are written; the terminator only when the result is
// shorter than `count`; a longer result returns -1.
int _vsnprintf(char *buffer, unsigned int count, const char *format, va_list arguments) {
    va_list measure;
    va_copy(measure, arguments);
    const int length = vsnprintf(NULL, 0, format, measure);
    va_end(measure);
    if (length < 0) return -1;
    if ((unsigned int)length < count) return vsnprintf(buffer, count, format, arguments);

    // No room for the terminator: format in full elsewhere and copy the first `count` characters.
    char *whole = malloc((size_t)length + 1);
    if (whole == NULL) jet2_unimplemented("_vsnprintf: out of memory");
    vsnprintf(whole, (size_t)length + 1, format, arguments);
    memcpy(buffer, whole, count);
    free(whole);
    return (unsigned int)length == count ? length : -1;
}

int _snprintf(char *buffer, unsigned int count, const char *format, ...) {
    va_list arguments;
    va_start(arguments, format);
    const int result = _vsnprintf(buffer, count, format, arguments);
    va_end(arguments);
    return result;
}

int _stricmp(const char *left, const char *right) {
    return strcasecmp(left, right);
}
