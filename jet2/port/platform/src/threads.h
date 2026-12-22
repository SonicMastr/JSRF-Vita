// Threads the layer starts: Win32 handles, exit codes, suspension, priorities and placement.
#pragma once

#include <jet2_platform.h>

#include "thread_object.h"

namespace jet2 {

// Starts a thread of a role for the layer's own use (the I/O worker, the log writer). The handle is Win32's.
HANDLE start_thread(Role role, DWORD (*routine)(void*), void* parameter);

// The live threads, for the stall watch's report: calls visit for each, under sync_lock.
void for_each_thread(void (*visit)(const ThreadObject& thread, void* context), void* context);

}  // namespace jet2
