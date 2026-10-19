#pragma once
// Spec M18-D5, "The render thread": on the PS Vita the render loop leaves the process main thread, because a thread's
// CPUs are fixed when it starts and the main thread's when the program is linked (vita-elf-create's
// sceUserMainThreadCpuAffinityMask). `main` parses the command line, then runs the whole boot (SDL, the renderer, the
// game's start and the render loop) on a thread it creates with the layout's render placement, and waits for it.
#include "cli.h"

namespace host::native_host {

// Creates the render thread with xplat_thread_create_placed: the render row's CPU under --thread-layout m18 (every CPU
// under default) at 160, the process main thread's priority before M18, with the main thread's 512 KiB stack
// (vita::kMainStackBytes). It runs boot(options) and returns its result; boot ends the process itself on most paths.
// The render loop raises the thread to 96 once SDL's audio thread has started (boot.cpp).
int run_on_render_thread(const Options& options);

}  // namespace host::native_host
