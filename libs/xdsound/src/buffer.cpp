#include "buffer.h"

#include <algorithm>

#include "clock.h"

namespace xdsound::detail {

Buffer* as_buffer(void* pointer) {
    auto* b = static_cast<Buffer*>(pointer);
    return b && b->magic == kBufferMagic ? b : nullptr;
}

DWORD bytes_per_second(const Buffer& b) {
    // SetFrequency overrides the sample rate; the block size stays the format's.
    return b.frequency ? b.frequency * b.format.nBlockAlign : b.format.nAvgBytesPerSec;
}

DWORD update(Buffer& b) {
    if (!b.playing || b.bytes == 0) return b.position;
    const uint64_t t = now();
    const uint64_t elapsed = t > b.position_time ? t - b.position_time : 0;
    uint64_t advanced = elapsed * bytes_per_second(b) / 10'000'000;   // 100 ns ticks
    const DWORD block = std::max<DWORD>(1, b.format.nBlockAlign);
    advanced -= advanced % block;                                       // whole sample frames only
    uint64_t p = uint64_t(b.position) + advanced;
    if (b.looping) {
        const uint64_t start = b.loop_length ? b.loop_start : 0;
        const uint64_t length = b.loop_length ? b.loop_length : b.bytes;
        if (p >= start + length) p = start + (p - start) % length;
    } else if (p >= b.bytes) {
        // A one-shot that reached its end stops by itself; the game's wrapper notices through GetStatus (0x00170AD2).
        // The cursor is parked at the end so later reads still see it there, never past it.
        b.playing = false;
        b.position = b.bytes;
        p = b.bytes;
    }
    return DWORD(p);
}

void rebase(Buffer& b) {
    b.position = update(b);
    b.position_time = now();
}

}  // namespace xdsound::detail
