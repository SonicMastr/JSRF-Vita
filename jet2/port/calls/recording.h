// The game thread's side of a call, for the entry points (entry_points.cpp): which thread it is on, the sync point
// before a draw, and the record. Defined in engine.cpp; the record write is inline here.
#pragma once

#include <stdint.h>
#include <string.h>

#include <atomic>

#include "../profile/ab_switch.h"
#include "buffers.h"
#include "engine.h"
#include "held_constants.h"
#include "held_textures.h"
#include "platform.h"
#include "record_write.h"
#include "recorded_state.h"
#include "records.h"
#include "sizes.h"

namespace jet2::calls {

// The game thread's stack, kept by start(). The port's thread-local variables are emulated and cost a call, so the
// game thread is told by its stack (spec M30-D7).
extern StackBounds game_stack;

// A line in the port's log; nothing before start().
void log_line(const char* line);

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

// ---- what the buffers' headers say (spec m48) -----------------------------------------------------------------------

// One word that everything bumps after which something looked up in a buffer's header or facts could be wrong
// (mesh_records.h). Never 0 once bumped, and read with no order: a thread that frees a buffer the game thread draws
// would be wrong in the game's own calls too.
namespace detail {
extern std::atomic<uint32_t> buffer_generation;
}
inline void buffers_changed() { detail::buffer_generation.fetch_add(1, std::memory_order_relaxed); }
inline uint32_t buffers_generation() { return detail::buffer_generation.load(std::memory_order_relaxed); }

// Before a record that can draw, and before a waiting entry: the state words that differ and the draw's action are
// sent to the device layer (spec M30-D4, D6).
void sync_point();

// ---- the record write (spec M30-D3, D7) -----------------------------------------------------------------------------

// What the inline record write below reads and counts in. A record is written where its call is taken, so that the
// common case calls nothing: a copy of a known size and a few loads and stores (CPU capture m30i-cpu2). This namespace
// is for that write, for engine.cpp and for the tests of the two; nothing else uses it.
namespace detail {

struct EngineState {
    Mode mode = Mode::Inline;    // what mode() answers
    gxm::Ring* ring = nullptr;   // the device thread's ring in thread mode, null in the others
    Counters counters;           // since start(); counters() adds what the ring and the device thread count
};
extern EngineState engine;   // engine.cpp alone writes mode and ring

// A record too large for the ring (a large UP draw) is not written: this returns once everything before it has been
// played, after which the caller makes the call itself. A draw's sync point has already been made.
__attribute__((noinline, cold)) void wait_for_a_record_too_large();

// A record written into the ring, for the calls lines.
__attribute__((always_inline)) inline void count_record(RecordType type, uint32_t bytes) {
    engine.counters.records++;
    engine.counters.record_bytes += bytes;
    engine.counters.records_by_type[static_cast<uint32_t>(type)]++;
}

// write_record()'s body.
__attribute__((always_inline)) inline bool write(RecordType type, const void* record, uint32_t record_bytes,
                                                 const void* tail, uint64_t tail_bytes) {
    if (engine.mode != Mode::Thread) return false;   // the caller makes the call
    const uint32_t bytes = put_record(*engine.ring, type, record, record_bytes, tail, tail_bytes);
    if (bytes == 0) {
        wait_for_a_record_too_large();
        return false;
    }
    count_record(type, bytes);
    return true;
}

}  // namespace detail

// Writes the record into the ring in thread mode. False when the caller is to make the call itself: in inline and
// check mode, and in thread mode when the record is too large for the ring, after the device thread has played
// everything before it.
bool write_record(RecordType type, const void* record, uint32_t record_bytes, const void* tail, uint64_t tail_bytes);

// write_record() for a record whose type and size are known where it is made: done in place. The calls left on its way
// are the memcpy of a tail and, for every few records, the ring's wake().
template <class Record>
__attribute__((always_inline)) inline bool recorded(const Record& record, const void* tail = nullptr,
                                                    uint64_t tail_bytes = 0) {
    return detail::write(Record::kType, &record, sizeof record, tail, tail_bytes);
}

// recorded() for a tail of whole words, copied in place: a run of state words is mostly one or two, and the memcpy of a
// tail is a call (spec M33).
template <class Record>
__attribute__((always_inline)) inline bool recorded_words(const Record& record, const uint32_t* words, uint32_t count) {
    if (detail::engine.mode != Mode::Thread) return false;
    const uint32_t bytes = static_cast<uint32_t>(sizeof record) + count * 4;
    if (bytes > detail::engine.ring->max_record_bytes()) return recorded(record, words, uint64_t(count) * 4);
    uint8_t* at = start_record(*detail::engine.ring, Record::kType, &record, sizeof record, bytes);
    uint32_t* tail = reinterpret_cast<uint32_t*>(at + sizeof record);
    for (uint32_t i = 0; i < count; i++) tail[i] = words[i];
    detail::engine.ring->commit();
    detail::count_record(Record::kType, bytes);
    return true;
}

// As write_record(), for a tail the caller fills in place before commit_record(): answers where the tail starts, or
// null where write_record() would answer false.
uint8_t* reserve_record(RecordType type, const void* record, uint32_t record_bytes, uint64_t tail_bytes);
void commit_record();

// ---- the frame's first draw ------------------------------------------------------------------------------------------

// True while the frame's first draw is waited for: device/phase_marks.cpp sets it at a present's end and clears it in
// the mark. A draw asks before it calls jet2_phase_first_draw (JET2_M61_MARK, entry_points.cpp). Game thread only.
extern bool first_draw_due;

// ---- what is already said (spec M33) --------------------------------------------------------------------------------

// What the game thread last recorded of the state whose calls only store (recorded_state.h). Game thread only.
extern RecordedState recorded_state;

// JET2_M33_SAME_STATE: whether a call that repeats it is left out. Off, it is recorded; what is remembered is the same.
extern ab::Switch same_state_switch;
extern ab::Switch compare_words_switch;   // JET2_M38_TRANSFORM: same_matrix_words() (recorded_state.h)

// Read where the call says nothing new: thread mode alone records, and the others make every call.
inline bool leaves_repeats_out() { return detail::engine.mode == Mode::Thread && same_state_switch.on(); }
// JET2_M33_SAME_SHADER: the same for SetVertexShader.
extern ab::Switch same_shader_switch;
inline bool leaves_shader_repeats_out() { return detail::engine.mode == Mode::Thread && same_shader_switch.on(); }

// ---- the vertex shader constants (spec M33, held_constants.h) --------------------------------------------------------

extern HeldConstants held_constants;
// The textures held back for the next draw (held_textures.h).
extern HeldTextures held_textures;
extern ab::Switch textures_switch;
inline bool holds_textures() { return detail::engine.mode == Mode::Thread && textures_switch.on(); }   // game thread only

// JET2_M33_CONSTANTS: whether the constants are held back until a draw. Off, every call is recorded.
extern ab::Switch constants_switch;

inline bool holds_constants() { return detail::engine.mode == Mode::Thread && constants_switch.on(); }

// Records what is pending: before a draw (sync_point) and before whatever else must find the writes in their order.
void send_constants();

// ---- the frame (spec M30 section 12) --------------------------------------------------------------------------------

// Whether Swap records the device's part of Present and waits only for the frame before (spec M30-D20, D21): thread
// mode, unless switched off. Decided by start().
bool frames_in_flight();
// After a frame's last record, in flight: wakes the device thread and returns once the frame before this one has been
// played to its end.
void end_device_frame();
// Waits until every record is played, counted as a wait of the waiting entry `index`.
void wait_counted_as(uint32_t index);
// jet2_calls_enter_waiting() without check mode's look at its reads: for an entry that thread mode makes without a wait
// (HostSkipDraw, spec M30-D21; Swap, D22).
void enter_waiting_unchecked(uint32_t index);
// check mode, at the end of a frame's Swap, where thread mode's waits until the frame before has been played: the
// reads of that frame are looked at (spec M30-D22).
void end_frame_of_reads();

// ---- what the split entries and the dynamic draws need (spec M30-D13 to D15) ----------------------------------------

// What the game thread keeps of its own calls, from start(). Read only outside inline mode.
struct GameCopies {
    void* stream_buffer = nullptr;       // SetStreamSource's for stream 0, and its stride
    uint32_t stream_stride = 0;
    uint32_t stream_data = 0;            // the Data that stream_facts was found by
    BufferFacts* stream_facts = nullptr;
    uint32_t base_vertex = 0;            // SetIndices'
    uint32_t vertex_shader = 2;          // SetVertexShader's; Jet2's handle starts at 2, D3DFVF_XYZ
    void* colour = nullptr;              // the bound targets as Jet2's device layer has them once all is played (D14)
    void* depth = nullptr;
};
GameCopies& game_copies();
VertexBuffers& vertex_buffers();

// An XResource's Data, its second word (Jet2 host/xd3d.h; sizes.h), and the memory at that 32-bit address.
inline uint32_t resource_data(const void* resource) {
    uint32_t data;
    memcpy(&data, static_cast<const uint8_t*>(resource) + kResourceDataOffset, sizeof data);
    return data;
}
inline uint8_t* resource_memory(uint32_t address) {
    return reinterpret_cast<uint8_t*>(static_cast<uintptr_t>(address));
}

// What the game thread counts for the calls line (spec M30-D12).
void count_dynamic_lock();
void count_copied_draw(uint64_t bytes);
void count_answer_differing();

// Before a draw from a dynamic buffer that is made by reference (spec M30-D13): thread mode returns once the device
// thread has played every record, and check mode looks at its reads as at any wait.
void wait_before_reference_draw();

// check mode: while one lives, draws note no reads. Thread mode makes them at once, so nothing they read is read late
// (spec M30-D16).
class UnnotedReads {
public:
    UnnotedReads();
    ~UnnotedReads();
    UnnotedReads(const UnnotedReads&) = delete;
    UnnotedReads& operator=(const UnnotedReads&) = delete;
};

// The game thread's copy of the transforms it gave SetTransform (spec M30-D5).
void keep_transform(uint32_t state, const void* matrix);
namespace detail {
alignas(32) extern uint8_t transforms[kTransforms][kMatrixBytes];   // engine.cpp
}
// The copy of `state`'s matrix, or of state 0's where there is none.
__attribute__((always_inline)) inline const void* kept_transform(uint32_t state) {
    return detail::transforms[state < kTransforms ? state : 0];
}
void copy_transform(uint32_t state, void* matrix);

}  // namespace jet2::calls
