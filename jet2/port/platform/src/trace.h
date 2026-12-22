// What the game's thread did last, and what failed: for a run that stops presenting or ends early, where no debugger
// and no other thread's stack can be read.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace jet2 {

// Remembers one of the main thread's calls into the layer (the last few are kept); nothing for other threads.
// name must live for the program (a literal); caller is __builtin_return_address(0) of the function the game called.
void trace_call(const char* name, const void* caller);
// A wait that returned after two seconds or more, or timed out after asking for 100 ms or more: the first twenty are
// logged.
void trace_wait(const char* name, const void* caller, uint64_t began_us, unsigned milliseconds, unsigned result);
// A file that could not be opened: each path is logged once, up to a limit.
void trace_failed_open(const char* path, const char* why);

}  // namespace jet2
