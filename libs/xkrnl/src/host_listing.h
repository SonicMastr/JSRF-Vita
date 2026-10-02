#pragma once
// The names in a host directory, for the callers that need all of them at once.
#include <xplat/xplat.h>

#include <string>
#include <vector>

namespace xkrnl::detail {

// Every entry name in `host_dir` (no "." or ".."), in the host's order; empty if the folder cannot be listed.
inline std::vector<std::string> list_host_directory(const std::string& host_dir) {
    std::vector<std::string> names;
    xplat_list_dir(
        host_dir.c_str(),
        [](void* user, const char* name) {
            static_cast<std::vector<std::string>*>(user)->push_back(name);
            return 1;   // keep going
        },
        &names);
    return names;
}

}  // namespace xkrnl::detail
