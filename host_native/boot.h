#pragma once
// jsrf-native's boot (spec M14-D9): the recompiled game on any host, with no x86 code. It takes the hybrid host's steps
// (host/boot.cpp) where they are the same (the command line, the log, the XBE and its symbols, the kernel, the
// libraries' services, the window, input, audio, lockstep and the render loop, most of them in host_common/) and
// differs where x86 code ran: the XBE is mapped into a guest block anywhere in the host's address space, translated
// code reaches the kernel through import ids in the thunk table and the XDK replacements through overrides, and every
// guest thread runs its translation on an arena stack block.
#include "cli.h"

namespace host::native_host {

// Runs the game until it stops, the window is closed or --run-for elapses; never returns on those paths (the process
// ends with the exit code README lists). Returns 1 when the boot is refused, 2 for a command line it cannot take.
int boot(const Options& options);

}  // namespace host::native_host
