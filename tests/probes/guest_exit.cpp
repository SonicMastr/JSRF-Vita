// Test helper for spec M2 §3.1: a guest-requested exit must end the process without running the
// CRT's shutdown while other guest threads are still running.
// Usage: jsrf_exit_probe <log file> [return-from-main]; the optional
// argument returns from main() the old way, so the difference can be seen by hand.
//  - A guest thread logs in a loop and never stops, like a game thread that is still running when the guest asks to
//    leave.
//  - A second guest thread calls HalReturnToFirmware after a short delay, as XapiBootToDash does.
//  - main() waits for the exit request and then ends the process the way boot() does.
// The probe also owns a static object whose destructor logs "CRT static destructors ran". ExitProcess skips static
// destructors and a return from main() runs them, so that line is the observable difference between the two endings:
// the test expects it to be absent. With the old ending the same probe died with an access violation (0xC0000005)
// while the CRT tore down under the running threads.
#include <xkrnl/functions.h>
#include <xkrnl/kernel.h>

#include <filesystem>
#include <string>

#include "log.h"
#include "runtime/guest_exit.h"
#include "guest_block.h"

namespace {

void XBOXAPI log_forever(xkrnl::PVOID) {
    for (;;) host::log::write(host::log::Level::Info, "probe: a guest thread is still logging");
}

void XBOXAPI return_to_firmware_soon(xkrnl::PVOID) {
    xkrnl::delay_execution(0, false, -500'000);   // 50 ms, relative: gives the logging thread time to start
    xkrnl::HalReturnToFirmware(4);   // parks this thread
}

bool start_guest_thread(xkrnl::PKSTART_ROUTINE routine) {
    xkrnl::HANDLE thread = 0;
    // The probe's kernel has its own arena and xmem's base is 0 (as in jsrf.exe), so a host variable is a guest one.
    return xkrnl::PsCreateSystemThreadEx(xmem::GuestPtr<xkrnl::HANDLE>::from(&thread), 0, 0, 0, nullptr, routine, 0,
                                         xkrnl::FALSE, xkrnl::FALSE, 0) == 0;
}

// Runs at CRT shutdown only if the process ends by returning from main() (see the header comment).
struct StaticDestructorMarker {
    ~StaticDestructorMarker() { host::log::write(host::log::Level::Info, "CRT static destructors ran"); }
} g_static_destructor_marker;

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    const std::filesystem::path log_file = argv[1];
    const bool return_from_main = argc > 2 && std::string(argv[2]) == "return-from-main";
    std::string err;
    if (!host::log::init(log_file, err)) return 3;
    // Never freed, like HostRuntime in jsrf.exe: ~Kernel would wait forever for the logging thread.
    xkrnl::Kernel* kernel = new xkrnl::Kernel(xkrnl::Config{}, xkrnl::HostHooks{});
    kernel->make_current();
    if (!start_guest_thread(test_support::routine<&log_forever>()) ||
        !start_guest_thread(test_support::routine<&return_to_firmware_soon>()))
        return 4;
    const xkrnl::ExitReason reason = kernel->wait_for_exit();
    if (return_from_main) {
        host::log::write(host::log::Level::Info, "guest stopped: %s", xkrnl::describe(reason));
        host::log::flush();
        return 0;
    }
    host::runtime::end_process_after_guest_stop(reason);
}
