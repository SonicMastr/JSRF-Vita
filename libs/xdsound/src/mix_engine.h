#pragma once
// Between the API layer and the mixer core (spec M6-D1, D2): the voices the mixer sees, the listener and the deferred
// 3D settings, and the mix clock that renders to the outputs.
//
// Locks: the API lock (lock.h) is taken first, then the mixer lock, a leaf. The mix clock's DPC takes only the mixer
// lock, so it never waits for a guest thread inside a DirectSound call.
#include <cstdint>

#include "buffer.h"
#include "spatial.h"

namespace xdsound::detail {

// Every buffer the API layer created, so a listener change can reach them all. Call with the API lock held.
void register_buffer(Buffer& b);
void unregister_buffer(Buffer& b);

// Copies `b`'s mixing state into the mixer (its gains from volume, headroom and 3D). Call with the API lock held,
// after any change the mixer must hear.
void publish(const Buffer& b);
// Takes `b` out of the mixer. Call before its data or the buffer itself is freed: the mixer reads the data.
void withdraw(const Buffer& b);

// The listener (M6-D6). A setter with DS3D_DEFERRED changes pending_listener(); commit_deferred() applies every
// pending listener and buffer setting and republishes every buffer. Call with the API lock held.
Listener3d& listener();
Listener3d& pending_listener();
void mark_listener_pending();
void commit_deferred();
// Republishes every buffer, after an immediate listener change.
void republish_all();
// The value a 3D setter changes: the buffer's source now (dwApply = DS3D_IMMEDIATE, 0) or its pending copy
// (DS3D_DEFERRED, 1).
Source3d& source_for(Buffer& b, uint32_t apply);
// After a 3D setter: republishes an immediate change; a deferred one waits for commit_deferred().
void after_3d_change(const Buffer& b, uint32_t apply);

// The mix clock (M6-D2): a kernel timer every 10 ms whose DPC renders the audio since its last tick to the outputs.
// Started by DirectSoundCreate once the host called set_outputs (even with none); harmless to start twice.
void start_mix_clock();
// Renders the output frames of (last tick, t] to the outputs, then makes t the last tick. The DPC calls it with the
// clock's time; tests call it directly.
void mix_until(uint64_t t);
// Forgets the voices, the listener and the clock's last tick (tests).
void reset_mixing();

}  // namespace xdsound::detail
