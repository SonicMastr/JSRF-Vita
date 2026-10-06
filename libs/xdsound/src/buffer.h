#pragma once
// A sound buffer (spec M3a §4.4, M6): real memory, a play cursor computed from the clock, and its 3D settings. The
// mixer reads a copy of it (mix_engine.h).
#include <cstdint>

#include "spatial.h"
#include "xdsound/dsound_types.h"

namespace xdsound::detail {

constexpr DWORD kBufferMagic = 0x42534458;   // "XDSB": a pointer the game passes back is checked against it

struct Buffer {
    DWORD magic = kBufferMagic;
    DWORD refcount = 1;
    WAVEFORMATEX format{};
    uint8_t* data = nullptr;
    DWORD bytes = 0;
    bool owns_data = false;       // false after SetBufferData: the memory is the game's
    DWORD frequency = 0;          // 0 = the format's nSamplesPerSec
    LONG volume = 0;
    DWORD headroom = 0;
    DWORD loop_start = 0;
    DWORD loop_length = 0;        // 0 = the whole buffer
    bool playing = false;
    bool looping = false;
    DWORD position = 0;           // the cursor when it last changed (Play, Stop, SetCurrentPosition, SetFrequency)
    uint64_t position_time = 0;   // the clock at that moment
    // 3D (spec M6-D6): only for a buffer created with DSBCAPS_CTRL3D. A setter called with DS3D_DEFERRED changes
    // `pending`, which CommitDeferredSettings copies to `source`.
    bool is3d = false;
    Source3d source;
    Source3d pending;
    bool has_pending = false;
};

// Everything below is lock-free and must be called with the ApiLock (lock.h) held.

// The buffer behind a pointer from the game; nullptr if it is not one xdsound created.
Buffer* as_buffer(void* pointer);
// Brings `position`/`playing` up to the present (a one-shot that ran past its end stops) and returns the cursor.
DWORD update(Buffer& b);
// Moves the reference point to now, so a change of rate or position starts from the current cursor.
void rebase(Buffer& b);
DWORD bytes_per_second(const Buffer& b);

}  // namespace xdsound::detail
