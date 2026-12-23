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
//
// Writes no call announces are left to the verification (verify.h).
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "phases.h"
#include "fast_hash.h"
#include "tracker.h"

// For the game's sources, which know nothing of the rest.
extern "C" void jet2_memory_written(const void * memory);

namespace jet2::device {

extern Tracker tracker;
extern bool timing;   // --device-timing

inline uint32_t generation(uintptr_t base) { return tracker.generations.of(base); }
inline void written(uintptr_t base) { tracker.generations.written(base); }
inline void mission_loaded() { tracker.generations.everything_written(); }
// The frame's number, never 0.
inline uint32_t frame() { return tracker.schedule.frame(); }

// Microseconds of the monotonic clock.
uint64_t now_us();

// The end of a frame (Present): the options are read at the first one, and the "device:" line is logged once a second.
void frame_end();

// HashBytes of host/device.cpp: the hash, its time counted while timing.
uint64_t timed_hash(const void * data, size_t bytes);

// HostGetTexture's "is Jet2's hash to be made?", its time counted while timing.
bool texture_needs_hash(int why, const void * data, size_t bytes, uint64_t & fast, bool has_texture);

// Adds the time of the enclosing block to a counter while timing.
template <uint64_t Counters::*Field>
class TimeScope {
public:
    TimeScope() : start_(timing ? now_us() : 0) {}
    ~TimeScope() {
        if (start_) tracker.counters.*Field += now_us() - start_;
    }

private:
    uint64_t start_;
};

using PrepareScope = TimeScope<&Counters::prepare_us>;   // includes the textures it has hashed
using FetchScope = TimeScope<&Counters::fetch_us>;
using HashScope = TimeScope<&Counters::hash_us>;

extern bool frame_phases;   // env JET2_FRAME_PHASES=1
extern Phases phases;

// One D3D draw call of the game: counted, timed, and its caller kept for the log.
extern const void * draw_caller;

class DrawScope {
public:
    explicit DrawScope(const void * caller) {
        if (frame_phases && phases.waiting_for_draw()) phases.first_draw(now_us());
        draw_caller = caller;
        tracker.counters.draws++;
    }

private:
    TimeScope<&Counters::draw_us> time_;
};

inline void kept_draw() { tracker.counters.kept++; }
inline void fetched(size_t bytes) { tracker.counters.attribute_bytes += bytes; }

}  // namespace jet2::device
