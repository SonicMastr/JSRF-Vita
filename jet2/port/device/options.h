// The device layer's options, from ux0:data/jsrf/jet2.cfg or the environment (hooks.cpp reads them):
//   --device-timing 1|0          the once-a-second "device:" line with times (JET2_DEVICE_TIMING)
//   --verify-kept all|off|<N>    verify each kept draw and texture once every N frames (default 32), at every use and
//                                log every unnoticed change (all), or never (off) (JET2_VERIFY_KEPT)
//   --verify-longest <N>         a resource that keeps passing waits twice as long each time, up to N frames
//                                (default 256; 0: every wait is the interval) (JET2_VERIFY_LONGEST)
//   --verify-thread 1|0          the turns are verified on a worker (default) or on the game thread
//                                (JET2_VERIFY_THREAD); "all" always verifies on the game thread
//   --check-address 1|0          with the null renderer, count the draws that read constants below c96 through a0
//                                (JET2_CHECK_ADDRESS; address_check.h)
//   --prepare parts|full|check   make again only the parts of a draw whose state changed (the default), every part, or
//                                both and compare (JET2_PREPARE; prepare_parts.h)
#pragma once

#include <string>

#include "prepare_parts.h"

namespace jet2::device {

struct Options {
    bool timing = false;
    bool verify_all = false;
    unsigned verify_interval = 32;
    unsigned verify_longest = 256;
    bool verify_thread = true;
    bool check_address = false;
    PrepareMode prepare = PrepareMode::kParts;
};

// False when the name is not one of these options or the value is not one of its values (options is then unchanged).
bool apply_option(Options & options, const std::string & name, const std::string & value);

}  // namespace jet2::device
