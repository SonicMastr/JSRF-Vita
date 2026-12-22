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
// native_path, then each part matched whatever its case when the exact name is not there.
std::string find_path(const std::string& path);
// Drops what find_path remembers of folders (after the layer creates, renames or removes anything).
void forget_listings();

}  // namespace jet2
