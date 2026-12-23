// The port's switches for the call engine (spec M30-D9), as host/platform_main.cpp has them: --device-thread or
// JET2_DEVICE_THREAD (inline, thread or check) and JET2_CALL_RING_KB.
#pragma once

#include "engine.h"

namespace jet2::calls {

// `option` is --device-thread's value, `environment` JET2_DEVICE_THREAD's, which stands before it, and `ring_kb`
// JET2_CALL_RING_KB's; each null or empty when not given. A value that is not understood, or a ring size outside 64 to
// 1024 KB, is told to `report`; the default is inline and a ring of 128 KB.
Options read_options(const char* option, const char* environment, const char* ring_kb, void (*report)(const char*));

}  // namespace jet2::calls
