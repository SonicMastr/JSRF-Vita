#pragma once
#include <xkrnl/kernel.h>

namespace host::runtime {

// Ends the process after the guest asked to stop (spec M2 §3.1): logs "guest stopped: <reason>", flushes the log and
// calls ExitProcess(0). It never returns. Returning from main() instead is wrong while guest threads still run: the
// CRT would then run static destructors and close the log's FILE* under them (final M2 review, Important 1).
[[noreturn]] void end_process_after_guest_stop(xkrnl::ExitReason reason);

}  // namespace host::runtime
