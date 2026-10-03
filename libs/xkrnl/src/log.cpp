#include "xkrnl/log.h"

#include <cstdarg>
#include <cstdio>

#include "kernel_state.h"

namespace xkrnl {

void log(LogLevel level, const char* format, ...) {
    // Format here and pass the text through "%s": detail::log is itself variadic and has no va_list form.
    char line[512];
    va_list args;
    va_start(args, format);
    std::vsnprintf(line, sizeof line, format, args);
    va_end(args);
    detail::log(level, "%s", line);   // detail::log drops the line when no kernel is current
}

void warn_once(const char* function, uint32_t value, const char* what) {
    detail::warn_once(function, value, what);
}

}  // namespace xkrnl
