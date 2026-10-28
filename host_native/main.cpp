// jsrf-native (spec M14-D9, M15-D2): the recompiled game, with jsrf.exe's command line minus the options
// that patch or run x86 code.
#include <cstdio>
#include <string>

#include <xplat/xplat.h>

#include "boot.h"
#include "cli.h"
#if defined(__vita__)
#include "log.h"
#include "vita/render_thread.h"
#include <psp2/kernel/processmgr.h>
#endif

namespace {
int run(int argc, char** argv) {
    std::string err;
#if defined(__vita__)
    auto options = host::parse_vita_cli(argc, argv, "ux0:data/jsrf/jsrf.cfg", err);
#else
    auto options = host::parse_cli(argc, argv, host::exe_dir(), err);
#endif
    // Spec M18-D5, the CPU3 amendment: --cpu3 asks the kernel before any thread is placed (a desktop's choice is off).
    if (options && !host::resolve_cpu3(*options, xplat_cpu_usable(3) != 0, err)) options.reset();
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
#if defined(__vita__)
    // Spec M18-D5: the render loop runs on a thread made with the layout's render placement, not on this one, whose
    // CPUs were fixed when the program was linked. This thread waits for it; the census and the thread log name it.
    xplat_thread_register_current("main");
    return host::native_host::run_on_render_thread(*options);
#else
    return host::native_host::boot(*options);
#endif
}
}  // namespace

int main(int argc, char** argv) {
    const int result = run(argc, argv);
#if defined(__vita__)
    // M15-D9: startup failures can follow VitaGL mapping the newlib heap. The device's smoke run showed
    // BLOCK_IN_USE when CRT teardown freed that heap; every returned startup result uses process teardown instead.
    host::log::flush();
    std::fflush(nullptr);
    sceKernelExitProcess(result);
#endif
    return result;
}
