#pragma once
// A sound buffer (spec M3a §4.4, M6): real memory, a play cursor computed from the clock, and its 3D settings. The
// mixer reads a copy of it (mix_engine.h).
#include <xkrnl/host_table.h>
#include <xmem/guest.h>

#include <cstddef>
#include <cstdint>

#include "spatial.h"
#include "xdsound/dsound_types.h"

namespace xdsound::detail {

constexpr DWORD kBufferMagic = 0x42534458;   // "XDSB": an address the game passes back is checked against it

// What the game holds: a pointer to this record in the kernel pool (spec M14-D4). The game never reads inside it, so
// it is only the magic and the reference count; everything else is host state, kept in buffer_table() under the
// record's guest address.
struct BufferRecord {
    DWORD magic;
    DWORD refcount;
};
static_assert(sizeof(BufferRecord) == 8 && offsetof(BufferRecord, refcount) == 4);

// A buffer's host state.
struct Buffer {
    xmem::GuestAddr record = 0;   // the BufferRecord this state belongs to
    WAVEFORMATEX format{};
    // The sound's bytes, as a guest address: contiguous memory xdsound allocated, or the game's own memory after
    // SetBufferData. The mixer gets a host pointer when the voice is published.
    xmem::GuestAddr data = 0;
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

// Every buffer's host state, by its record's guest address.
xkrnl::HostTable<Buffer>& buffer_table();
// The record behind a buffer's host state.
BufferRecord& record_of(const Buffer& b);

// Everything below is lock-free and must be called with the ApiLock (lock.h) held.

// The buffer behind an address from the game; nullptr if it is not one xdsound created. A stray address is looked up
// in the table first, so it is never dereferenced.
Buffer* as_buffer(xmem::GuestAddr address);
// Brings `position`/`playing` up to the present (a one-shot that ran past its end stops) and returns the cursor.
DWORD update(Buffer& b);
// Moves the reference point to now, so a change of rate or position starts from the current cursor.
void rebase(Buffer& b);
DWORD bytes_per_second(const Buffer& b);

}  // namespace xdsound::detail
