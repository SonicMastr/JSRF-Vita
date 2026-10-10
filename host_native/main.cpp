// jsrf-native (spec M14-D9, M15-D2): the recompiled game, with jsrf.exe's command line minus the options
// that patch or run x86 code.
#include <cstdio>
#include <string>

#include "boot.h"
#include "cli.h"
#if defined(__vita__)
#include "log.h"
#endif

int main(int argc, char** argv) {
    std::string err;
#if defined(__vita__)
    const auto options = host::parse_vita_cli(argc, argv, "ux0:data/jsrf/jsrf.cfg", err);
#else
    const auto options = host::parse_cli(argc, argv, host::exe_dir(), err);
#endif
    if (!options) {
#if defined(__vita__)
        // Parsing precedes boot's logger; preserve bad config errors for a device with no console (M15-D9).
        std::string log_error;
        host::log::init("ux0:data/jsrf/jsrf.log", log_error);
        host::log::write(host::log::Level::Error, "jsrf-native: %s", err.c_str());
        host::log::flush();
#endif
        std::fprintf(stderr, "jsrf-native: %s\n%s", err.c_str(), host::kUsage);
        return 2;
    }
    if (options->check_layout) {
        std::fprintf(stderr, "jsrf-native: --check-layout is jsrf.exe's (its fixed address range)\n");
        return 2;
    }
    return host::native_host::boot(*options);
}
