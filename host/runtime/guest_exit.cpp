#include "runtime/guest_exit.h"

#include <windows.h>

#include "log.h"

namespace host::runtime {

void end_process_after_guest_stop(xkrnl::ExitReason reason) {
    log::write(log::Level::Info, "guest stopped: %s", xkrnl::describe(reason));
    log::flush();
    // ExitProcess, not "return from main()", for the same reason the trap path uses it (host/boot.cpp on_trap). A
    // normal return runs the CRT's exit(): static destructors, then every open stdio stream is closed, including the
    // log's. That happens while the guest's other threads are still running: HalInitiateShutdown returns to its
    // caller and HalReturnToFirmware parks only the calling thread. A thread that logged then would write through a
    // closed FILE*. ExitProcess skips the CRT shutdown and terminates the other threads (the log was flushed above).
    ExitProcess(0);
}

}  // namespace host::runtime
