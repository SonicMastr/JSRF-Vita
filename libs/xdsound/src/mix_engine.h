#pragma once
// Between the API layer and the mixer core (spec M6-D1, D2): the voices the mixer sees, the listener and the deferred
// 3D settings, and the mix clock that renders to the outputs.
//
// Locks: the API lock (lock.h) is taken first, then the mixer lock, a leaf. The mix clock's DPC takes only the mixer
// lock, so it never waits for a guest thread inside a DirectSound call.
#include <xkrnl/latency.h>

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
// What the mixer holds for `b`, or nullptr (tests; call with no tick running).
const struct VoiceState* published_voice(const Buffer& b);

// The listener (M6-D6). A setter with DS3D_DEFERRED changes pending_listener(); commit_deferred() applies every
// pending listener and buffer setting and republishes what changed. Call with the API lock held.
Listener3d& listener();
Listener3d& pending_listener();
void mark_listener_pending();
void commit_deferred();
// An immediate listener change: commit_listener() first applies the listener's own pending settings (as the
// original's CDirectSound does), then republish_3d() republishes every 3D buffer against the new listener.
void commit_listener();
void republish_3d();
// Whether dwApply asks for a deferred change: bit 0, DS3D_DEFERRED (the original tests dwApply & 1).
bool is_deferred(uint32_t apply);
// The value a 3D setter changes: the buffer's pending copy for a deferred call, otherwise the source itself, after
// the buffer's own pending settings were committed (an immediate call commits them in the original).
Source3d& source_for(Buffer& b, uint32_t apply);
// After a 3D setter: republishes an immediate change; a deferred one waits for commit_deferred().
void after_3d_change(const Buffer& b, uint32_t apply);

// The mix clock (M6-D2): a kernel timer every 10 ms whose DPC renders the audio since its last tick to the outputs.
// Started by DirectSoundCreate once the host called set_outputs (even with none); harmless to start twice.
void start_mix_clock();
// Renders the output frames of (last tick, t] to the outputs, then makes t the last tick. The DPC calls it with the
// clock's time; tests call it directly.
void mix_until(uint64_t t);
// Forgets the voices, the listener, the clock's last tick, the buffers' and the DirectSound objects' host state (tests).
void reset_mixing();
// Forgets every DirectSound object's host state (dsound.cpp; reset_mixing calls it).
void forget_directsound_objects();

// Spec M18-D5's late mix ticks: the DPC that was due at `due` (kernel interrupt time, 100 ns) ran at `ran`; due 0 (the
// timer not armed yet) records nothing. The DPC calls it; tests call it with their own times.
void note_tick_ran(uint64_t due, uint64_t ran);
// The lateness of every mix tick so far, threshold 10 ms (xdsound::mix_tick_lateness summarizes it).
xkrnl::LatencyHistogram& tick_lateness();

}  // namespace xdsound::detail
