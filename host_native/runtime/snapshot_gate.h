#pragma once
// Spec M19-D8: the post's copies run while the draw thread already runs. The draw's first reads of anything copied (a copied class's draw
// method, the model walker) come milliseconds after a job starts, so the game thread posts the job first, makes the copies, and the draw
// waits here only if it gets to a read before the copies are done. This moves the copies (about 0.27 ms on the Vita) off the critical
// path: the draw thread no longer idles while they are made.
//
// State: 0 ready (nothing pending), 1 the game thread is copying, 2 the draw thread waits for it. One game thread and one draw thread;
// begin and end are the game thread's, wait the draw thread's.
#include <atomic>

namespace native {

extern std::atomic<int> g_snapshot_gate_state;
bool install_snapshot_gate();   // the semaphore; false when it cannot be made
void remove_snapshot_gate();
void snapshot_gate_begin();   // game thread, before the job is posted
void snapshot_gate_end();     // game thread, when its copies are made
void snapshot_gate_wait_slow();
// Draw thread, before any read of copied data: one load when nothing is pending.
inline void snapshot_gate_wait() {
    if (g_snapshot_gate_state.load(std::memory_order_acquire) != 0) snapshot_gate_wait_slow();
}

}  // namespace native
