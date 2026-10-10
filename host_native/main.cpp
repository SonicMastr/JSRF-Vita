// jsrf-native (spec M14-D9): the recompiled game on a 64-bit host, with jsrf.exe's command line minus the options
// that patch or run x86 code.
#include <cstdio>
#include <string>

#include "boot.h"
#include "cli.h"

int main(int argc, char** argv) {
    std::string err;
    const auto options = host::parse_cli(argc, argv, host::exe_dir(), err);
    if (!options) {
        std::fprintf(stderr, "jsrf-native: %s\n%s", err.c_str(), host::kUsage);
        return 2;
    }
    if (options->check_layout) {
        std::fprintf(stderr, "jsrf-native: --check-layout is jsrf.exe's (its fixed address range)\n");
        return 2;
    }
    return host::native_host::boot(*options);
}
