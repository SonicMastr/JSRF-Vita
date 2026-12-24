// What the patched Jet2 sources (device_patches.py) call. host/textures.cpp and host/device.cpp ask it what to hash
// again; the calls through which the game can change a resource's memory tell it so:
//
//   D3DVertexBuffer_Lock                                       device::written(buffer->Data)
//   D3DSurface_LockRect, D3DTexture_LockRect,
//   D3DVolumeTexture_LockBox, D3DResource_Register,
//   D3DDevice_CopyRects (all through HostTextureTouched)       device::written(Data)
//   freed contiguous memory (D3DResource_Release,
//   D3D_FreeContiguousMemory)                                  device::written(memory)
//   in the game: CBufferBase::GetIndexData, CWrappedBuffer::WrapBuffers' index pointer,
//   CTextureSurface::Unlock                                    jet2_memory_written
//   a mission's files loaded (HostTextureMission)              device::mission_loaded()
//   in the game: WideBlockFreed, which every free that can
//   unmap memory calls first (verifier.h)                      jet2_memory_releasing
//
// Writes no call announces are left to the verification (verify.h).
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

#include "../calls/recording.h"
#include "../profile/ab_switch.h"
#include "../profile/game_hooks.h"
#include "address_check.h"
#include "compare.h"
#include "constants_memo.h"
#include "draw_math.h"
#include "fast_hash.h"
#include "generation_memo.h"
#include "geometry_sample.h"
#include "handle_memo.h"
#include "keep_policy.h"
#include "kept_table.h"
#include "late_ticks.h"
#include "phases.h"
#include "pixel_key_memo.h"
#include "placement.h"
#include "prepare_parts.h"
#include "position_program.h"
#include "recent.h"
#include "target_map.h"
#include "temporary_rows.h"
#include "tracker.h"
#include "unset_memory.h"

// For the game's sources, which know nothing of the rest.
extern "C" void jet2_memory_written(const void * memory);
extern "C" void jet2_memory_releasing(const void * block, size_t bytes);

// A draw call of the game thread's, for the frame phases (phase_marks.cpp): the first after a present ends the update.
void jet2_phase_first_draw(void);
// A tick of the game's logic, drawn or not (HostSkipDraw): the frame phases line counts them.
void jet2_phase_tick(void);

namespace jet2::device {

extern Tracker tracker;
extern ab::Switch sample_later;   // JET2_M33_SAMPLE: a kept draw's sample words are read by the worker (tracker.h)
extern ab::Switch half_looks;     // JET2_M45_LOOKS: a kept draw's sample words are looked at every second frame
extern ab::Switch kept_hot;       // JET2_M33_TABLE: a kept draw is looked up in a table of two lines (kept_table.h)
extern ab::Switch pixel_memo;     // JET2_M33_PIXELKEY: a state's pixel shader by the words it is made from
extern ab::Switch scalar_compare; // JET2_M33_SCALAR: small compares in core registers, no NEON-to-core move
extern ab::Switch digest_memo;    // JET2_M33_PIXELDIGEST: the pixel key memo by a digest of the words
extern ab::Switch changed_windows;   // JET2_M47_DIGEST: only the windows with a written word are digested again
extern ab::Switch one_barrier;    // JET2_M47_BARRIER: a kept draw's buffer generations behind one fence
extern ab::Switch prepare_fast;   // JET2_M33_PREPARE: the short ways of PlaceQuick, CurrentTargets, Prepare and DrawPlaced
extern ab::Switch quick_inputs;   // JET2_M56_INPUTS: Prepare's change tests first read their inputs where they lie
extern ab::Switch ask_draw;       // JET2_M56_ASK: the lines a draw reads late are asked for at its start
extern bool timing;        // --device-timing
extern bool sampled;       // the draw being made is one that is timed (counters.h)
extern uint64_t heavy_us;  // time of hashing and texture creation so far, left out of the sampled times
extern bool frame_dumps;   // JSRF_DUMP is set, so host/device.cpp's Dumping() must look
extern HandleGenerations handles;   // the shader handle table's changes

inline uint32_t generation(uintptr_t base) { return tracker.generations.of(base); }
// The generation first, the count after: what generation_memo.h needs.
inline void written(uintptr_t base) {
    tracker.generations.written(base);
    tracker.announced.fetch_add(1, std::memory_order_release);
}
inline void mission_loaded() {
    tracker.generations.everything_written();
    tracker.announced.fetch_add(1, std::memory_order_release);
}
// The frame's number, never 0.
inline uint32_t frame() { return tracker.schedule.frame(); }

// Microseconds of the monotonic clock.
uint64_t now_us();

// A line into the port's log.
void log_line(const char * line);

// The end of a frame (Present): the options are read at the first one, and the "device:" line is logged once a second.
void frame_end();

// JET2_EVERY_TICK=1: every tick of the game's logic is drawn, so a tick is a frame and two runs draw the same frames
// (the frame digest compares them). The game then runs slower than real time below 60 frames a second.
inline bool every_tick() {
    static const bool on = [] { const char * v = getenv("JET2_EVERY_TICK"); return v && atoi(v) != 0; }();
    return on;
}

// JET2_MAX_TICKS=1..4: the ticks of logic a drawn frame may hold when the frames are late (late_ticks.h).
inline int max_ticks() {
    static const int ticks = max_ticks_of(getenv("JET2_MAX_TICKS"));
    return ticks;
}

// HashBytes of host/device.cpp: the hash, its time counted while timing.
uint64_t timed_hash(const void * data, size_t bytes);

// HostGetTexture's "is the texture to be hashed now?" (tracker.h), its time counted while timing.
bool texture_needs_hash(int why, const void * data, size_t bytes, Verify & verify, uint64_t & fast, bool has_texture);

// Adds the time of the enclosing block in a sampled draw, without its hashing and texture creation.
template <uint64_t Counters::*Field>
class SampledScope {
public:
    SampledScope() : start_(sampled ? now_us() : 0), heavy_(heavy_us) {}
    ~SampledScope() {
        if (start_) tracker.counters.*Field += now_us() - start_ - (heavy_us - heavy_);
    }

private:
    uint64_t start_, heavy_;
};

// Adds the time of the enclosing block to a counter every time, while timing: the rare costly events.
template <uint64_t Counters::*Field>
class HeavyScope {
public:
    HeavyScope() : start_(timing ? now_us() : 0) {}
    ~HeavyScope() {
        if (!start_) return;
        const uint64_t took = now_us() - start_;
        tracker.counters.*Field += took;
        heavy_us += took;
    }

private:
    uint64_t start_;
};

using PrepareScope = SampledScope<&Counters::prepare_us>;
using FetchScope = SampledScope<&Counters::fetch_us>;
using HashScope = HeavyScope<&Counters::hash_us>;
using CreateScope = HeavyScope<&Counters::create_us>;

extern bool frame_phases;   // env JET2_FRAME_PHASES=1; these two are phase_marks.cpp's
extern Phases phases;

// One D3D draw call of the game: counted, one in SAMPLE_EVERY timed, and its caller kept for the log.
extern const void * draw_caller;
extern uint32_t draw_number;

class DrawScope {
public:
    // by_class_: the timers by actor class (jet2/port/profile) time every draw under the actor drawing. They are the
    // game thread's; the device thread plays the same draws back through this scope and leaves them alone.
    explicit DrawScope(const void * caller)
        : outer_(sampled), by_class_(jet2_actor_times && jet2::calls::is_game_thread()) {
        if (by_class_) jet2_actor_draw_begin();
        jet2_phase_first_draw();
        draw_caller = caller;
        tracker.counters.draws++;
        if (timing && !(++draw_number & (SAMPLE_EVERY - 1))) {
            sampled = true;
            tracker.counters.sampled_draws++;
            start_ = now_us();
            heavy_ = heavy_us;
        }
    }
    ~DrawScope() {
        if (start_) tracker.counters.draw_us += now_us() - start_ - (heavy_us - heavy_);
        sampled = outer_;
        if (by_class_) jet2_actor_draw_end();
    }

private:
    bool outer_, by_class_;
    uint64_t start_ = 0, heavy_ = 0;
};

inline void kept_draw() { tracker.counters.kept++; }
inline void fetched(size_t bytes) { tracker.counters.attribute_bytes += bytes; }

}  // namespace jet2::device
