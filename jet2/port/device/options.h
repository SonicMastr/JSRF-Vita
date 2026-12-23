// The device layer's options, from ux0:data/jsrf/jet2.cfg or the environment (hooks.cpp reads them):
//   --device-timing 1|0          the once-a-second "device:" line with times (JET2_DEVICE_TIMING)
//   --verify-kept all|off|<N>    verify each kept draw and texture once every N frames (default 32), at every use and
//                                log every unnoticed change (all), or never (off) (JET2_VERIFY_KEPT)
//   --verify-thread 1|0          the turns are verified on a worker (default) or on the game thread
//                                (JET2_VERIFY_THREAD); "all" always verifies on the game thread
//   --check-address 1|0          with the null renderer, count the draws that read constants below c96 through a0
//                                (JET2_CHECK_ADDRESS; address_check.h)
#pragma once

#include <string>

namespace jet2::device {

struct Options {
    bool timing = false;
    bool verify_all = false;
    unsigned verify_interval = 32;
    bool verify_thread = true;
    bool check_address = false;
};

// False when the name is not one of these options or the value is not one of its values (options is then unchanged).
bool apply_option(Options & options, const std::string & name, const std::string & value);

}  // namespace jet2::device
