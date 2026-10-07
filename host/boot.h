#pragma once
#include "cli.h"
#include "guest_arena.h"

namespace host {

// Loads, patches and starts the XBE (spec §6.2). It returns only for a failure before the guest starts (exit code 1:
// a bad XBE or symbols, a missing --data folder, a layout problem, no 128 MB below 2 GB to reserve for the guest arena,
// or no usable GPU, which is refused at startup with `rhi: ...` before the entry thread starts, spec M3a §4.5). Once
// the guest runs, the process always ends inside boot(),
// through ExitProcess because guest threads may still be running. The exit codes after the guest has started:
//   0x7A  a trap (the guest called something not implemented), from the trap handler;
//   0     the guest stopped (a reboot, return to the dashboard or shutdown request, or its last thread exited)
//         (runtime::end_process_after_guest_stop);
//   0     the window was closed (log line `window closed`);
//   0     --run-for elapsed (log line `run-for elapsed`);
//   1     the renderer failed while running (`rhi: ...`);
//   3     --hash-compare found a difference (`lockstep: diverged at frame <n> ...`);
//   4     lockstep stopped: the token watchdog or a deadlock (deterministic mode).
// `arena` is the guest arena range main() reserved first thing (spec M4b-D2), which becomes the kernel's address space.
// `reservation_start`/`reservation_end` bound jsrf.exe's .text$00xbe array (see loader::check_layout).
int boot(const Options& opts, const GuestArenaReservation& arena, const KernelStateSlot& state_slot,
         const void* reservation_start,
         const void* reservation_end);

}  // namespace host
