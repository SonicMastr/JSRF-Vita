#pragma once
#include "xplat/xplat.h"

namespace xplat_vita {
// Main/event thread only. The shared input module publishes this snapshot under its existing lock (M4a-D7).
bool init_pad();
void shutdown_pad();
void poll_pad();
xplat_pad_state pad_state();
}  // namespace xplat_vita
