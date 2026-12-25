// Where the paths the game and host write are on this device.
#pragma once

#include <string>

namespace jet2 {

struct Roots {
    std::string base, data, userdata, cache;
};

void set_roots(const Roots& roots);
Roots roots();

// The text of a path mapped: backslashes, the Xbox drive letters, device names (ux0:, host0:) and relative paths.
std::string native_path(const std::string& path);

}  // namespace jet2
