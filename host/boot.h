#pragma once
#include "cli.h"

namespace host {

// Loads, patches and starts the XBE (spec §6.2). Returns the process exit code; a trap exits the
// process with 0x7A from inside the trap handler. `reservation_start`/`reservation_end` bound
// jsrf.exe's .text$00xbe array (see loader::check_layout).
int boot(const Options& opts, const void* reservation_start, const void* reservation_end);

}  // namespace host
