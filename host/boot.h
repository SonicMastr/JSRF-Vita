#pragma once
#include "cli.h"

namespace host {

// Loads, patches and starts the XBE (spec §6.2). It returns only for a failure before the guest starts (exit code 1).
// Once the guest runs, the process ends inside boot(): a trap exits with 0x7A from the trap handler, and a guest-
// requested stop exits with 0 (runtime::end_process_after_guest_stop). `reservation_start`/`reservation_end` bound
// jsrf.exe's .text$00xbe array (see loader::check_layout).
int boot(const Options& opts, const void* reservation_start, const void* reservation_end);

}  // namespace host
