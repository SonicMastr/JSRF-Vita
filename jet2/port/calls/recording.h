// The game thread's side of a call, for the entry points (entry_points.cpp): which thread it is on, the sync point
// before a draw, and the record. Defined in engine.cpp.
#pragma once

#include <stdint.h>

#include "platform.h"
#include "records.h"

namespace jet2::calls {

// The game thread's stack, kept by start(). The port's thread-local variables are emulated and cost a call, so the
// game thread is told by its stack (spec M30-D7).
extern StackBounds game_stack;

// Logs `name` once as called off the game thread.
void log_off_game_thread(const char* name);

inline bool is_game_thread() {
    const uintptr_t here = reinterpret_cast<uintptr_t>(__builtin_frame_address(0));
    return here - game_stack.low < game_stack.bytes;
}

// True on the game thread after start(). Otherwise `name` is logged once, and the caller makes the call as it is.
inline bool on_game_thread(const char* name) {
    if (is_game_thread()) return true;
    log_off_game_thread(name);
    return false;
}

// Before a record that can draw, and before a waiting entry: the state words that differ and the draw's action are
// sent to the device layer (spec M30-D4, D6).
void sync_point();

// Writes the record into the ring in thread mode. False when the caller is to make the call itself: in inline and
// check mode, and in thread mode when the record is too large for the ring, after the device thread has played
// everything before it.
bool write_record(RecordType type, const void* record, uint32_t record_bytes, const void* tail, uint64_t tail_bytes);

template <class Record>
bool recorded(const Record& record, const void* tail = nullptr, uint64_t tail_bytes = 0) {
    return write_record(Record::kType, &record, sizeof record, tail, tail_bytes);
}

// The game thread's copy of the transforms it gave SetTransform (spec M30-D5).
void keep_transform(uint32_t state, const void* matrix);
void copy_transform(uint32_t state, void* matrix);

}  // namespace jet2::calls
