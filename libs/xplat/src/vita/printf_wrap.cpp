// newlib's formatters on the PS Vita, given C99's length modifiers (libs/xplat/src/common/printf_c99.h says why: VitaSDK
// builds newlib without _WANT_IO_C99_FORMATS, so "%zu" printed "zu" and shifted every later argument).
//
// libs/xplat/CMakeLists.txt links every Vita executable that uses xplat with
//     --wrap=_svfprintf_r --wrap=_vfprintf_r --wrap=vfprintf
// so the linker sends each call to one of those to the __wrap_ function here, which rewrites the format and calls
// newlib's own through its __real_ name. The three are where every printf-family call of newlib ends (the installed
// libc.a, arm-vita-eabi-nm):
//   _svfprintf_r   the string formatters: snprintf, vsnprintf, sprintf, vsprintf, asprintf, vasprintf, asnprintf,
//                  vasnprintf (each calls it from an object of its own, so the call is wrapped);
//   _vfprintf_r    the stream formatters: printf, fprintf, vprintf and their _r forms;
//   vfprintf       defined in the same object as _vfprintf_r and calling it there, a call --wrap cannot redirect (it
//                  renames only undefined references), so vfprintf itself is wrapped.
// The integer-only family (iprintf, siprintf, _svfiprintf_r ...) is not: nothing in the repository calls it, and
// newlib's assert message, which does, uses no C99 modifier.
//
// A call into newlib's libc reaches its archive after xplat's, so the linker would not come back for these definitions;
// the same link options name them as undefined from the start (-u), which pulls this object in when it scans xplat.
#include <cerrno>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>

#include "common/printf_c99.h"

// The rewrite's spellings for arm-vita-eabi (ILP32, AAPCS): z and t read an int-sized word, j a long long. A vararg is
// passed the same way whatever its integer type, so the rewritten conversion reads exactly the argument the caller passed.
static_assert(sizeof(size_t) == sizeof(int) && sizeof(ptrdiff_t) == sizeof(int) &&
                  sizeof(intmax_t) == sizeof(long long),
              "the Vita's size_t, ptrdiff_t and intmax_t");

extern "C" {

// newlib's own (stdio.h declares _vfprintf_r and vfprintf; _svfprintf_r is newlib-internal, local.h).
int __real__svfprintf_r(struct _reent* reent, FILE* stream, const char* format, va_list arguments);
int __real__vfprintf_r(struct _reent* reent, FILE* stream, const char* format, va_list arguments);
int __real_vfprintf(FILE* stream, const char* format, va_list arguments);

int __wrap__svfprintf_r(struct _reent* reent, FILE* stream, const char* format, va_list arguments);
int __wrap__vfprintf_r(struct _reent* reent, FILE* stream, const char* format, va_list arguments);
int __wrap_vfprintf(FILE* stream, const char* format, va_list arguments);

int __wrap__svfprintf_r(struct _reent* reent, FILE* stream, const char* format, va_list arguments) {
    const xplat::detail::C99Format rewritten(format);
    if (rewritten.out_of_memory()) {
        errno = ENOMEM;
        return -1;
    }
    return __real__svfprintf_r(reent, stream, rewritten.c_str(), arguments);
}

int __wrap__vfprintf_r(struct _reent* reent, FILE* stream, const char* format, va_list arguments) {
    const xplat::detail::C99Format rewritten(format);
    if (rewritten.out_of_memory()) {
        errno = ENOMEM;
        return -1;
    }
    return __real__vfprintf_r(reent, stream, rewritten.c_str(), arguments);
}

int __wrap_vfprintf(FILE* stream, const char* format, va_list arguments) {
    const xplat::detail::C99Format rewritten(format);
    if (rewritten.out_of_memory()) {
        errno = ENOMEM;
        return -1;
    }
    return __real_vfprintf(stream, rewritten.c_str(), arguments);
}

}  // extern "C"
