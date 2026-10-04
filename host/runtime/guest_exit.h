#pragma once
#include <xkrnl/kernel.h>

namespace host::runtime {

// Ends the process after the guest asked to stop (spec M2 §3.1): logs "guest stopped: <reason>", flushes the log and
// calls ExitProcess(0). It never returns. Returning from main() instead is wrong while guest threads still run: the
// CRT would then run static destructors and close the log's FILE* under them.
[[noreturn]] void end_process_after_guest_stop(xkrnl::ExitReason reason);

// Logs `line` (Info), flushes the log and ends the process with `code` through ExitProcess, for the same reason as
// end_process_after_guest_stop. Used when the window is closed or --run-for elapses (code 0) and when the renderer
// fails (code 1) (spec M3a §4.5).
[[noreturn]] void end_process(unsigned code, const char* line);

}  // namespace host::runtime
