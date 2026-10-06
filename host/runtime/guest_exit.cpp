#include "runtime/guest_exit.h"

#include <windows.h>

#include <string>

#include <xdsound/xdsound.h>

#include "log.h"
#include "patch/ab_harness.h"

namespace host::runtime {

void end_process(unsigned code, const char* line) {
    xdsound::flush_outputs();   // the audio dump's last second and its header sizes (spec M6 criterion 3)
    const std::string ab = patch::ab_summary();   // how much an A/B run compared (spec M7 criterion 3)
    if (!ab.empty()) log::write(log::Level::Info, "%s", ab.c_str());
    log::write(log::Level::Info, "%s", line);
    log::flush();
    // ExitProcess, not "return from main()", for the same reason the trap path uses it (host/boot.cpp on_trap). A
    // normal return runs the CRT's exit(): static destructors, then every open stdio stream is closed, including the
    // log's. That happens while the guest's other threads are still running: HalInitiateShutdown returns to its
    // caller and HalReturnToFirmware parks only the calling thread. A thread that logged then would write through a
    // closed FILE*. ExitProcess skips the CRT shutdown and terminates the other threads (the log was flushed above).
    ExitProcess(code);
}

void end_process_after_guest_stop(xkrnl::ExitReason reason) {
    const std::string line = std::string("guest stopped: ") + xkrnl::describe(reason);
    end_process(0, line.c_str());
}

}  // namespace host::runtime
