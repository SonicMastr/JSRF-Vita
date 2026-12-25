// The worker of verifier.h on the Vita: one low-priority thread (the platform's Worker placement), woken at a frame's
// end and during it after every Tracker::LOOKS_A_WAKE looks. Compiled only by the port build.
#pragma once

#include "verifier.h"

namespace jet2::device {

// Starts the worker of verifier. False when the thread or its semaphore could not be made; the turns then stay on the
// device layer's thread.
bool start_verify_thread(Verifier & verifier);

// Tells the worker that jobs are queued.
void wake_verify_thread();

}  // namespace jet2::device
