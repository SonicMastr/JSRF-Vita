// The device layer's two options, from ux0:data/jsrf/jet2.cfg or the environment (hooks.cpp reads them):
//   --device-timing 1|0          the once-a-second "device:" line with times (JET2_DEVICE_TIMING)
//   --verify-kept all|off|<N>    verify each kept draw and texture once every N frames (default 32), at every use and
//                                log every unnoticed change (all), or never (off) (JET2_VERIFY_KEPT)
#pragma once

#include <string>

namespace jet2::device {

struct Options {
    bool timing = false;
    bool verify_all = false;
    unsigned verify_interval = 32;
};

// False when the name is not one of these options or the value is not one of its values (options is then unchanged).
bool apply_option(Options & options, const std::string & name, const std::string & value);

}  // namespace jet2::device
