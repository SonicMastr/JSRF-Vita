#pragma once
// The back's log when the back runs on the front's thread (spec M18-D4.1 "Logging"): a BackLog that forwards straight to
// xkrnl::warn_once and xkrnl::log, as today's code called them. The front's own uses of the back's pure functions
// (pipeline_state, pixel_key, fvf_info) log through it too.
#include <xd3d8_back/back_log.h>

namespace xd3d8::detail {

const BackLog& kernel_log();

}  // namespace xd3d8::detail
