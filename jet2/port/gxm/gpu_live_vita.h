// Razor's GPU live metrics of a run (gpu_live.h; SDK reference, Tools guide 2.7), asked for with JET2_GPU_LIVE:
//   JET2_GPU_LIVE=<0..3>    one metrics group for the whole run
//   JET2_GPU_LIVE=rotate    each group in turn, a report (60 frames) each, starting with 1
// The log gets "gxm live ..." lines every 60 presented frames. A measurement, not a timing run: the HUD module's own
// thread reads the trace beside the game.
//
// It needs a devkit and a hud_settings.ini that turns the live mode on (ENABLE = 1, HUD = 0, LIVE = 1), which the
// module reads from host0: or else app0: when it loads (guide 2.4). Without it the first call fails, its result is
// logged once (errors.h) and nothing more is asked for.
#pragma once

#include <cstdint>

namespace jet2::gxm {

// Loads the HUD module when JET2_GPU_LIVE is set. Before sceGxmInitialize (guide 2.1).
void load_gpu_live();

// The render thread, after a frame has been queued for display: starts the metrics on the first call, then takes
// the entries collected since the call before.
void gpu_live_presented(uint32_t frame);

}  // namespace jet2::gxm
