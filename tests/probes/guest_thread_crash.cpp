// Test helper for spec M2 §7 "Crash filter on a guest thread": proves the host's crash filter sees a crash on a
// thread created through PsCreateSystemThreadEx. Usage: jsrf_crash_probe <log file>. It installs the crash handler,
// starts a guest thread that writes to address 0, and waits. The crash ends the process; the integration test
// checks the CRASH block in the log and the exit code.
#include <xkrnl/functions.h>
#include <xkrnl/kernel.h>

#include <filesystem>
#include <string>

#include "log.h"
#include "runtime/crash.h"
#include "guest_block.h"

namespace {

void XBOXAPI crash_now(xkrnl::PVOID) {
    volatile int* null_pointer = nullptr;
    *null_pointer = 1;   // an access violation on the guest thread
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    const std::filesystem::path log_file = argv[1];
    std::string err;
    if (!host::log::init(log_file, err)) return 3;
    host::runtime::install_crash_handler(nullptr, log_file.parent_path() / "jsrf_crash_probe.dmp");
    xkrnl::Kernel kernel(xkrnl::Config{}, xkrnl::HostHooks{});
    kernel.make_current();
    xkrnl::HANDLE thread = 0;
    // The kernel has its own arena and xmem's base is 0 (as in jsrf.exe), so a host variable is a guest one.
    if (xkrnl::PsCreateSystemThreadEx(xmem::GuestPtr<xkrnl::HANDLE>::from(&thread), 0, 0, 0, nullptr,
                                      test_support::routine<&crash_now>(), 0, xkrnl::FALSE, xkrnl::FALSE, 0) != 0)
        return 4;
    kernel.wait_for_exit();   // the crash ends the process before this returns
    return 5;
}
