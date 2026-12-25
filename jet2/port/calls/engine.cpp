// The call engine (spec M30): start and stop, the game thread's sync point, and what the patched device layer and the
// hooks call (device_side.h).
#include "engine.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <atomic>
#include <mutex>
#include <vector>

#include "device_layer.h"
#include "device_side.h"
#include "device_thread.h"
#include "game_side.h"
#include "platform.h"
#include "read_check.h"
#include "recording.h"
#include "replay.h"
#include "report.h"
#include "sizes.h"
#include "state_words.h"
#include "waiting_names.h"

namespace jet2::calls {

StackBounds game_stack = {0, 0};
RecordedState recorded_state;
bool first_draw_due = false;
HeldConstants held_constants;
HeldTextures held_textures;
ab::Switch constants_switch("JET2_M33_CONSTANTS");
ab::Switch textures_switch("JET2_M33_HELD_TEXTURES");
ab::Switch same_state_switch("JET2_M33_SAME_STATE");
ab::Switch compare_words_switch("JET2_M38_TRANSFORM");
ab::Switch same_shader_switch("JET2_M33_SAME_SHADER");

namespace detail {
EngineState engine;
std::atomic<uint32_t> buffer_generation{0};
alignas(32) uint8_t transforms[kTransforms][kMatrixBytes];   // the game thread's copy (spec M30-D5)
}  // namespace detail

namespace {

constexpr uint64_t kReportUs = 2000000;   // the counts' line, every two seconds (spec M30-D12)

// The draw's action as last sent to the device layer (spec M30-D6).
struct DrawAction {
    int32_t action = -1;
    void* vtable = nullptr;
    void* object = nullptr;
    bool operator==(const DrawAction& other) const {
        return action == other.action && vtable == other.vtable && object == other.object;
    }
};

// The mode and the counters are in detail::engine, where the inline record write reads them (recording.h).
Mode& s_mode = detail::engine.mode;
Counters& s_counters = detail::engine.counters;

Platform* s_platform = nullptr;
bool s_flight = false;             // Swap leaves the frame in flight (spec M30-D20)
bool s_call_types = false;         // JET2_CALL_TYPES=1: the calls line is followed by the records by type
StateShadow s_shadow;
DrawAction s_sent_action;
uint32_t s_sent_ticks = 0;         // the game's ticks as last sent to the device thread (spec M30-D19)
DeviceThread s_device;
ReadCheck s_reads;   // check mode
GameCopies s_game_copies;          // the game thread's (spec M30-D13 to D15)
VertexBuffers s_vertex_buffers;    // the game thread's (spec M30-D13)
ab::Switch s_word_marks("JET2_M33_STATE_WORDS");
ab::Switch s_one_record("JET2_M33_STATE_ONE");          // the runs of a flush in one record
ab::Switch s_write_compare("JET2_M38_WRITE_COMPARE");   // marks_only_changes (state_marks.h)
ab::Switch s_flush_into_ring("JET2_M61_FLUSH");         // the record of runs written where it will lie
uint32_t s_unmarked_logged = 0;    // check mode: the lines find_unmarked_words() has logged
bool s_reads_unnoted = false;      // check mode: a draw that thread mode makes at once (UnnotedReads)
Counters s_reported;   // the counts at the last line
uint32_t s_interval_frames = 0;
uint64_t s_interval_start_us = 0;

// the calls off the game thread, each name logged once
std::atomic<const char*> s_called_before_start{nullptr};
std::mutex s_off_thread_mutex;
std::vector<const char*> s_off_thread_logged;

// A run of them into the ring, or into the device's arrays where calls are made at once.
__attribute__((always_inline)) inline void send_state_words(uint32_t first, const uint32_t* values, uint32_t count) {
    s_counters.state_words += count;
    s_counters.state_word_runs++;
    const StateWords record{{}, static_cast<uint16_t>(first), static_cast<uint16_t>(count)};
    if (recorded_words(record, values, count)) return;
    apply_state_words(first, values, count, jet2dev_RenderState, &jet2dev_TextureState[0][0]);
}

// The runs of one flush as one record, or into the device's arrays where calls are made at once.
void send_state_runs(const uint32_t* runs, uint32_t used) {
    if (recorded_words(StateRuns{{}}, runs, used)) return;
    apply_state_runs(runs, used, jet2dev_RenderState, &jet2dev_TextureState[0][0], jet2dev_D3DDevice_SetTexture);
}

// The held textures that differ from what was last recorded, as runs written from `out` on; answers their end.
__attribute__((always_inline)) inline uint32_t* append_textures(uint32_t* out) {
    held_textures.flush([&](uint32_t stage, void* texture) {
        if (recorded_state.texture(stage, texture)) return;
        *out = (kStateWords + stage) | kPointerWords << 16;
        memcpy(out + 1, &texture, sizeof texture);
        out += 1 + kPointerWords;
    });
    return out;
}

// The same as records of their own, for where no record of runs goes.
void send_textures() {
    held_textures.flush([](uint32_t stage, void* texture) {
        if (recorded_state.texture(stage, texture)) return;
        if (!recorded(SetTexture{{}, stage, texture})) jet2dev_D3DDevice_SetTexture(stage, texture);
    });
}

// The most a record of a draw's runs takes: every state word in a run of its own, and every stage's texture.
constexpr uint32_t kMostRunsBytes =
    sizeof(StateRuns) + (kRunWords + HeldTextures::kStages * (1 + kPointerWords)) * sizeof(uint32_t);

// JET2_M61_FLUSH: flush_state_words()'s record of runs written where it will lie in the ring, in place of runs made on
// the stack, walked again and copied. The record is the same, byte for byte. False, with nothing done, where that way
// is not taken: not thread mode, a switch of the older ways off, or the ring's place for the next record cannot take
// the largest one (at its end, or in a ring smaller than twice that).
__attribute__((always_inline)) inline bool write_state_runs_in_ring() {
    if (!s_flush_into_ring.on() || s_mode != Mode::Thread || !s_one_record.on() || !s_word_marks.on()) return false;
    gxm::Ring& ring = *detail::engine.ring;
    if (kMostRunsBytes > ring.max_record_bytes()) return false;
    uint8_t* const at = static_cast<uint8_t*>(ring.room_for(kMostRunsBytes));
    if (!at) return false;
    uint32_t* const tail = reinterpret_cast<uint32_t*>(at + sizeof(StateRuns));
    uint32_t run_count = 0;
    uint32_t* out = s_shadow.write_runs(D3D__RenderState, &D3D__TextureState[0][0], state_marks, tail, run_count);
    // the log line's counts, from the flush itself
    s_counters.state_words += static_cast<uint32_t>(out - tail) - run_count;
    s_counters.state_word_runs += run_count;
    if (held_textures.pending()) out = append_textures(out);
    if (out == tail) return true;
    const uint32_t bytes = static_cast<uint32_t>(reinterpret_cast<uint8_t*>(out) - at);
    const RecordHeader header{static_cast<uint16_t>(StateRuns::kType), static_cast<uint16_t>(bytes)};
    memcpy(at, &header, sizeof header);
    ring.commit_written(bytes);
    detail::count_record(StateRuns::kType, bytes);
    return true;
}

// flush_state_words() by runs made on the stack or one record a run: inline and check mode, the older switches' ways,
// and a draw near the ring's end. JET2_M33_STATE_WORDS=0 compares the eight words around every mark, as the marks of
// lines did; what is sent is the same either way, since every word that differs is marked. Out of line, so that the
// 2 KB of its runs are not in the frame of the way every draw takes.
__attribute__((noinline)) void flush_state_words_staged() {
    if (s_one_record.on()) {
        uint32_t runs[kRunWords + HeldTextures::kStages * (1 + kPointerWords)];
        uint32_t run_count = 0;
        uint32_t used = s_shadow.flush_runs(D3D__RenderState, &D3D__TextureState[0][0], state_marks, runs,
                                            !s_word_marks.on(), &run_count);
        s_counters.state_words += used - run_count;   // the log line's counts, from the flush itself
        s_counters.state_word_runs += run_count;
        if (held_textures.pending()) used = static_cast<uint32_t>(append_textures(runs + used) - runs);
        if (used) send_state_runs(runs, used);
    } else {
        if (held_textures.pending()) send_textures();
        s_shadow.flush(D3D__RenderState, &D3D__TextureState[0][0], state_marks,
                       [](uint32_t first, const uint32_t* values, uint32_t count) {
                           send_state_words(first, values, count);
                       },
                       !s_word_marks.on());
    }
}

// sync_point()'s flush of the state words.
__attribute__((always_inline)) inline void flush_state_words() {
    if (!write_state_runs_in_ring()) flush_state_words_staged();
}

// check mode: a word that differs without a mark was written past the names of state_names.h, and thread mode
// would draw with the old one. Counted, logged (the first ones) and sent.
void find_unmarked_words() {
    if (s_mode != Mode::Check) return;
    StateMarks every;
    s_shadow.flush(D3D__RenderState, &D3D__TextureState[0][0], every,
                   [](uint32_t first, const uint32_t* values, uint32_t count) {
                       s_counters.check_differences += count;
                       if (s_unmarked_logged < 16) {
                           s_unmarked_logged++;
                           char line[96];
                           snprintf(line, sizeof line, "calls: check: state word %u was written without its mark",
                                    static_cast<unsigned>(first));
                           s_platform->log(line);
                       }
                       send_state_words(first, values, count);
                   });
}

void send_draw_action() {
    DrawAction now;
    now.action = HostCurrentDrawAction(&now.vtable);
    now.object = HostDrawActionObject();
    if (now == s_sent_action) return;
    s_sent_action = now;
    s_counters.contexts++;
    if (recorded(Context{{}, now.action, now.vtable, now.object})) return;
    play_context(now.action, now.vtable, now.object);
}

// In thread mode the device thread has its own copy of the ticks, which the frame digest reads: it is sent when the
// game's has changed since the last sync point.
void send_ticks() {
    if (s_mode != Mode::Thread) return;   // jet2_calls_ticks() then reads the game's own
    const uint32_t ticks = static_cast<uint32_t>(HostTicks());
    if (ticks == s_sent_ticks) return;
    s_sent_ticks = ticks;
    recorded(Ticks{{}, ticks});   // a few bytes: always recorded in thread mode
}

// Frames are in flight in thread mode unless JET2_FRAME_IN_FLIGHT=0, or one of Jet2's test switches that read the
// game's clock in the device's part of Present is set (spec M30-D21). Says why not, once.
bool flight_wanted(Platform& platform) {
    const char* why = nullptr;
    char set[48];
    const char* asked = getenv("JET2_FRAME_IN_FLIGHT");
    if (asked && strcmp(asked, "0") == 0) why = "JET2_FRAME_IN_FLIGHT=0";
    for (const char* name : {"JSRF_SHOT", "JSRF_CAPTURE", "JSRF_BURST", "JSRF_REPORT"}) {
        if (why || !getenv(name)) continue;
        snprintf(set, sizeof set, "%s is set", name);
        why = set;
    }
    if (!why) return true;
    char line[96];
    snprintf(line, sizeof line, "calls: frames are not in flight: %s", why);
    platform.log(line);
    return false;
}

// The ring's size for `bytes` asked: the next power of two, as the ring wants (at least 64).
uint32_t ring_size(uint32_t bytes) {
    uint32_t size = 64;
    while (size < bytes && size < (1u << 30)) size *= 2;
    return size;
}

// Sets s_mode, and starts the device thread for thread mode: that needs the fourth core (spec M30-D9), and without it,
// or without a thread, the engine runs as inline.
void set_mode(const Options& options, Platform& platform) {
    s_mode = options.mode;   // before the thread starts: it may read it
    detail::engine.ring = nullptr;
    if (s_mode != Mode::Thread) return;
    const uint32_t ring_bytes = ring_size(options.ring_bytes);
    if (!platform.fourth_core()) {
        s_mode = Mode::Inline;
        platform.log("calls: mode inline (thread asked: no fourth core)");
    } else if (!s_device.start(platform, ring_bytes)) {
        s_mode = Mode::Inline;
        platform.log("calls: mode inline (thread asked: no device thread)");
    } else {
        detail::engine.ring = s_device.ring();
        char line[64];
        snprintf(line, sizeof line, "calls: mode thread, ring %u KB", static_cast<unsigned>(ring_bytes / 1024));
        platform.log(line);
    }
}

// Returns once the device thread has played every record. After it, until the next record, the game thread may call
// the device layer itself (spec M30-D7). True when it had to wait, with the time added to waited_us.
bool wait_for_device(uint64_t& waited_us) {
    if (s_mode != Mode::Thread || s_device.played()) return false;
    const uint64_t start_us = s_platform->now_us();
    s_device.wait_until_played();
    waited_us += s_platform->now_us() - start_us;
    return true;
}

void refresh_counters() {
    s_counters.ring_full_waits = s_device.full_waits();
    s_counters.frame_waits = s_device.frame_waits();
    s_counters.frame_wait_us = s_device.frame_wait_us();
    s_counters.device_busy_us = s_device.busy_us();
}

// The engine's own work on the ranges allocates and frees, and on the Vita every free of the game's heap is announced
// (jet2_memory_releasing): that is no change of the game's, and it would come in the middle of the work.
bool s_using_reads = false;

// check mode: at a waiting point, before anything else, the ranges the draws read are looked at again; at a frame's end
// (`check` is ReadCheck::end_frame) those of the frame before.
void check_reads(uint32_t (ReadCheck::*check)(Platform&) = &ReadCheck::check) {
    if (s_mode != Mode::Check || s_using_reads) return;
    s_using_reads = true;
    s_counters.check_differences += (s_reads.*check)(*s_platform);
    s_using_reads = false;
}

// The device's initial state is in the game's arrays (InitState): into the device's arrays at once, whatever the mode,
// and the game thread's transforms become identity, as InitState makes the device layer's.
void take_initial_state() {
    s_shadow.flush(D3D__RenderState, &D3D__TextureState[0][0], state_marks,
                   [](uint32_t first, const uint32_t* values, uint32_t count) {
                       apply_state_words(first, values, count, jet2dev_RenderState, &jet2dev_TextureState[0][0]);
                   });
    const float identity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    static_assert(sizeof identity == kMatrixBytes, "a matrix is sixteen floats");
    for (auto& transform : detail::transforms) memcpy(transform, identity, kMatrixBytes);
    recorded_state.forget();
    held_constants.forget();
    held_textures.forget();
}

}  // namespace

namespace detail {
void wait_for_a_record_too_large() { s_device.wait_until_played(); }
}  // namespace detail

void start(const Options& options, Platform* platform) {
    s_platform = platform;
    // the shadow is what the device's arrays hold now, and nothing has been sent
    s_shadow.assume(jet2dev_RenderState, &jet2dev_TextureState[0][0]);
    state_marks = StateMarks{};   // the game's arrays may differ from it anywhere
    marks_only_changes = s_write_compare.on();
    s_unmarked_logged = 0;
    s_sent_action = DrawAction{};
    s_sent_ticks = 0;
    reset_played();
    s_reads.clear();
    memset(detail::transforms, 0, sizeof detail::transforms);
    s_game_copies = GameCopies{};
    recorded_state = RecordedState{};
    held_constants = HeldConstants{};
    held_textures = HeldTextures{};
    s_vertex_buffers.clear();
    buffers_changed();   // what was looked up before is of another run
    s_reads_unnoted = false;
    s_counters = Counters{};
    s_counters.waits.assign(JET2_WAITING_COUNT, 0);
    s_reported = s_counters;
    s_device.reset_counts();
    s_interval_frames = 0;
    s_interval_start_us = platform->now_us();
    s_off_thread_logged.clear();
    game_stack = platform->current_stack();
    if (const char* name = s_called_before_start.exchange(nullptr)) log_off_game_thread(name);
    const char* types = getenv("JET2_CALL_TYPES");   // read once, here, as JET2_FRAME_IN_FLIGHT is
    s_call_types = types && strcmp(types, "1") == 0;
    set_mode(options, *platform);
    s_flight = s_mode == Mode::Thread && flight_wanted(*platform);
}

void stop() {
    s_device.stop();
    detail::engine.ring = nullptr;   // gone with the thread
    game_stack = {0, 0};
    s_platform = nullptr;
    s_mode = Mode::Inline;
    s_flight = false;
    marks_only_changes = false;
}

Mode mode() { return s_mode; }

const Counters& counters() {
    refresh_counters();
    return s_counters;
}

void frame_end() {
    if (!is_game_thread()) return;   // before start(), after stop(), or another thread
    s_vertex_buffers.next_frame();
    marks_only_changes = s_write_compare.on();   // either way is right at every write (state_marks.h)
    s_interval_frames++;
    const uint64_t now_us = s_platform->now_us();
    if (now_us - s_interval_start_us < kReportUs) return;
    refresh_counters();
    s_platform->log(report_line(s_mode, s_counters, s_reported, s_interval_frames, kJet2WaitingNames).c_str());
    if (s_call_types) s_platform->log(records_by_type_line(s_counters, s_reported, s_interval_frames).c_str());
    s_reported = s_counters;
    s_interval_frames = 0;
    s_interval_start_us = now_us;
}

void log_line(const char* line) {
    if (s_platform) s_platform->log(line);
}

void log_off_game_thread(const char* name) {
    if (!s_platform) {   // before start(), when there is no log yet: start() logs the first such name
        const char* none = nullptr;
        s_called_before_start.compare_exchange_strong(none, name);
        return;
    }
    std::lock_guard<std::mutex> lock(s_off_thread_mutex);
    for (const char* logged : s_off_thread_logged)
        if (strcmp(logged, name) == 0) return;
    s_off_thread_logged.push_back(name);
    char line[160];
    snprintf(line, sizeof line, "calls: %s called off the game thread", name);
    s_platform->log(line);
}

void send_constants() {
    static_assert(HeldConstants::kRows == kConstantRegisters, "a row for every register");
    held_constants.flush([](uint32_t row, const uint32_t* words, uint32_t rows) {
        const int32_t index = static_cast<int32_t>(row) - kConstantRegisterBias;
        const SetVertexShaderConstant record{{}, index, rows};
        if (recorded(record, words, uint64_t(rows) * kRegisterBytes)) return;
        jet2dev_D3DDevice_SetVertexShaderConstant(index, words, rows);
    });
}

void sync_point() {
    flush_state_words();
    find_unmarked_words();
    if (held_constants.pending()) send_constants();
    send_draw_action();
    send_ticks();
}

bool frames_in_flight() { return s_flight; }
void end_device_frame() { s_device.end_frame(); }
void end_frame_of_reads() { check_reads(&ReadCheck::end_frame); }

namespace {

// Before a wait, whose caller then runs the device layer's code or draws itself: what is pending is recorded, and
// nothing is known any more of what was recorded.
void forget_recorded() {
    send_textures();
    send_constants();
    held_constants.forget();
    recorded_state.forget();
    buffers_changed();   // the waiting call may free, make or register a buffer, or lock one that turns dynamic
}

}  // namespace

void wait_counted_as(uint32_t index) {
    forget_recorded();
    s_counters.waits[index]++;
    wait_for_device(s_counters.waiting_us);
}

void enter_waiting_unchecked(uint32_t index) {
    if (!on_game_thread(kJet2WaitingNames[index])) return;
    sync_point();
    wait_counted_as(index);
}

bool write_record(RecordType type, const void* record, uint32_t record_bytes, const void* tail, uint64_t tail_bytes) {
    return detail::write(type, record, record_bytes, tail, tail_bytes);
}

uint8_t* reserve_record(RecordType type, const void* record, uint32_t record_bytes, uint64_t tail_bytes) {
    if (s_mode != Mode::Thread) return nullptr;   // the caller makes the call
    if (uint8_t* tail = s_device.reserve(type, record, record_bytes, tail_bytes)) {
        detail::count_record(type, static_cast<uint32_t>(record_size(record_bytes, tail_bytes)));
        return tail;
    }
    detail::wait_for_a_record_too_large();   // as in write_record()
    return nullptr;
}

void commit_record() { s_device.commit(); }

GameCopies& game_copies() { return s_game_copies; }
VertexBuffers& vertex_buffers() { return s_vertex_buffers; }

void count_dynamic_lock() { s_counters.dynamic_locks++; }
void count_copied_draw(uint64_t bytes) {
    s_counters.copied_draws++;
    s_counters.copied_bytes += bytes;
}
void count_answer_differing() { s_counters.answers_differing++; }

void wait_before_reference_draw() {
    s_counters.reference_draws++;
    forget_recorded();
    check_reads();
    wait_for_device(s_counters.waiting_us);   // with the waiting entries' time: it is a wait of the same kind
}

UnnotedReads::UnnotedReads() { s_reads_unnoted = true; }
UnnotedReads::~UnnotedReads() { s_reads_unnoted = false; }

void keep_transform(uint32_t state, const void* matrix) {
    if (state < kTransforms) memcpy(detail::transforms[state], matrix, kMatrixBytes);
}

void copy_transform(uint32_t state, void* matrix) {
    if (state < kTransforms) memcpy(matrix, detail::transforms[state], kMatrixBytes);
}

}  // namespace jet2::calls

// ---- what the patched device layer and the hooks call (device_side.h) -----------------------------------------------

using namespace jet2::calls;

extern "C" {

void jet2_calls_wait_played(void) {
    if (!is_game_thread()) return;   // no other thread has records of its own to wait for
    forget_recorded();               // what the caller does next may change what was recorded
    wait_for_device(s_counters.waiting_us);
}

unsigned long jet2_calls_ticks(void) {
    // s_mode and the game's stack are set before the device thread starts and cleared after it has ended
    if (s_mode == Mode::Thread && !is_game_thread()) return played_ticks();
    return HostTicks();
}

// Jet2's ResetSizes has bound the device's own two targets, inside CreateDevice or Reset (spec M30-D14).
void jet2_calls_targets_bound(void* colour, void* depth) {
    s_game_copies.colour = colour;
    s_game_copies.depth = depth;
}

void jet2_calls_state_initialised(void) {
    // The caller is inside Direct3D_CreateDevice or D3DDevice_Reset, both waiting: it holds the device layer.
    take_initial_state();
}

void jet2_calls_pixel_shader(const void* definition) {
    if (on_game_thread("D3DDevice_SetPixelShader") && recorded(PixelShader{{}, definition})) return;
    jet2dev_set_pixel_shader(definition);
}

void* jet2_calls_draw_caller(void* fallback) {
    void* caller = played_caller();
    return caller ? caller : fallback;
}

void jet2_calls_read(const void* memory, size_t bytes) {
    // every draw of the thread mode calls this too: the mode is the first thing looked at
    if (s_mode != Mode::Check || s_reads_unnoted || !is_game_thread()) return;
    s_using_reads = true;   // a check in the middle of a note would forget what is being added
    s_reads.note(memory, bytes, played_draws(), played_caller());
    s_using_reads = false;
}

void jet2_calls_before_announcement(void) {
    // Any thread announces changes to memory; only the game thread's can be ahead of what has been played (spec
    // M30-D8).
    if (!is_game_thread()) return;
    check_reads();
    // counted apart from the waiting entries' time: an announcement comes from the game's own code, not from a call
    if (wait_for_device(s_counters.announcement_us)) s_counters.announcements_waited++;
}

void jet2_calls_program_constants(uint32_t first, uint32_t count) { held_constants.program_rows(first, count); }

void jet2_calls_enter_waiting(uint32_t index) {
    buffers_changed();   // on any thread: a loading thread may register or make a buffer
    if (!on_game_thread(kJet2WaitingNames[index])) return;
    check_reads();
    sync_point();
    wait_counted_as(index);
}

}  // extern "C"
