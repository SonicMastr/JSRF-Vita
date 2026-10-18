#include "kernel_log.h"

#include <xkrnl/log.h>

namespace xd3d8::detail {
namespace {

void forward_warn_once(void*, const char* function, uint32_t value, const char* message) {
    xkrnl::warn_once(function, value, message);
}

void forward_info(void*, const char* message) {
    xkrnl::log(xkrnl::LogLevel::Info, "%s", message);
}

}  // namespace

const BackLog& kernel_log() {
    static const BackLog log{&forward_warn_once, &forward_info, nullptr};
    return log;
}

}  // namespace xd3d8::detail
