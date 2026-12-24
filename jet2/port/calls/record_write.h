// A record going into the call ring (spec M30-D3): its bytes, and when the device thread gets to see it (D17). One code
// for both ways in: recorded() and write_record() (recording.h) and DeviceThread (device_thread.h).
//
// always_inline: where a record's type and size are constants, as in recorded(), this is a copy of a known size and a
// few loads and stores, and the ring's wake() is the one call, due every few records (CPU capture m30i-cpu2: the calls
// on this way were most of a record's cost).
#pragma once

#include <stdint.h>
#include <string.h>

#include "../gxm/ring.h"
#include "records.h"

namespace jet2::calls {

// Makes room in `ring` for a record of `bytes` bytes and writes its start: the fixed part, then the header over its
// first word. The caller writes the rest and commits. `bytes` is record_size() of the fixed part and the tail, and at
// most ring.max_record_bytes(). Answers where the record starts.
__attribute__((always_inline)) inline uint8_t* start_record(gxm::Ring& ring, RecordType type, const void* record,
                                                            uint32_t record_bytes, uint32_t bytes) {
    uint8_t* at = static_cast<uint8_t*>(ring.reserve(bytes));
    memcpy(at, record, record_bytes);
    const RecordHeader header{static_cast<uint16_t>(type), static_cast<uint16_t>(bytes)};
    memcpy(at, &header, sizeof header);
    return at;
}

// Writes a whole record, the fixed part and the tail, and commits it. Answers its bytes, or 0, and writes nothing, when it would be larger than the ring takes. The up to 3 bytes that rounding its size up to
// a multiple of 4 adds after a tail keep what the ring held there: the player never reads them.
__attribute__((always_inline)) inline uint32_t put_record(gxm::Ring& ring, RecordType type, const void* record,
                                                          uint32_t record_bytes, const void* tail,
                                                          uint64_t tail_bytes) {
    const uint64_t bytes = record_size(record_bytes, tail_bytes);
    if (bytes > ring.max_record_bytes()) return 0;
    uint8_t* at = start_record(ring, type, record, record_bytes, static_cast<uint32_t>(bytes));
    if (tail_bytes != 0) memcpy(at + record_bytes, tail, static_cast<size_t>(tail_bytes));
    ring.commit();
    // The frame's end: a sleeping device thread is woken for it, since the game part of Present may pace the game for a
    // long time before anything else is written (spec M30-D20). Other records wait for their group (DeviceThread::kGroup).
    if (type == RecordType::kPresentFrame) ring.wake();
    return static_cast<uint32_t>(bytes);
}

}  // namespace jet2::calls
