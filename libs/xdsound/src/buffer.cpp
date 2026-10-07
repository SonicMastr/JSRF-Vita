#include "buffer.h"

#include <algorithm>

#include "clock.h"

namespace xdsound::detail {

xkrnl::HostTable<Buffer>& buffer_table() {
    static xkrnl::HostTable<Buffer> table;
    return table;
}

BufferRecord& record_of(const Buffer& b) {
    return *xmem::host<BufferRecord>(b.record);
}

Buffer* as_buffer(xmem::GuestAddr address) {
    Buffer* b = address ? buffer_table().find(address) : nullptr;
    return b && record_of(*b).magic == kBufferMagic ? b : nullptr;
}

DWORD bytes_per_second(const Buffer& b) {
    // SetFrequency overrides the sample rate, so the format's byte rate scales with it (spec M3a §4.4). That holds
    // for PCM and for Xbox ADPCM (format tag 0x69), whose bytes per sample are not a whole number, so rate * block
    // size would be wrong. 64-bit: both factors are 32-bit.
    if (b.frequency == 0 || b.format.nSamplesPerSec == 0) return b.format.nAvgBytesPerSec;
    return DWORD(uint64_t(b.format.nAvgBytesPerSec) * b.frequency / b.format.nSamplesPerSec);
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
