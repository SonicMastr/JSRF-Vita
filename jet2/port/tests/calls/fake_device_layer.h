// A stand-in for Jet2's device layer (every jet2dev_ function, spec M30-D2) and for the game's side of the engine. Each
// call is written to a log with what it was handed as read at that moment, so that two runs of the same calls with
// equal logs were played the same.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <array>
#include <string>
#include <vector>

#include "state_words.h"

namespace fake {

using DeviceWords = std::array<uint32_t, jet2::calls::kStateWords>;

struct Call {
    std::string text;    // the function, its scalar arguments and a hash of the bytes its pointers point at
    std::string seen;    // the device's state words (a hash), the played action and the draw's caller
    DeviceWords words;   // the device's state words at the call
    void* caller;        // jet2_calls_draw_caller(nullptr) at the call
    int sequence;        // among all calls, the game's side included
    bool on_game_thread;   // on the thread that called reset()
    std::vector<uint8_t> vertices;   // what a draw read, when keep_drawn_vertices() asks
    bool menu, stage;                // the device's copies of the flags at the call (spec M30-D19)
    unsigned long ticks;             // jet2_calls_ticks() at the call
};

// Empty logs, both sides' state arrays zeroed, no draw action. The calling thread is the game thread.
void reset();

// Every later DrawVertices tells the engine, `times` times, that it read these bytes (jet2_calls_read), as the device
// layer does in check mode.
void set_draw_reads(const void* memory, size_t bytes, int times);

// While held, D3DDevice_DrawVertices does not return: a device thread that is busy.
void hold_draws(bool held);

// Every later draw also keeps the vertices it reads, in draw order, from its UP data or from stream 0 as the fake was
// last told (Jet2's Fetch reads the same bytes): what a draw by reference and its copy must share.
void keep_drawn_vertices(bool keep);
// What jet2dev_HostSkipDraw answers (0 without a call).
void set_skip_draw_answer(int answer);
// What jet2dev_single_stream answers (true without a call), and the handle it was last asked about.
void set_single_stream(bool single);
uint32_t single_stream_asked();
// Every later D3DVertexBuffer_Lock answers this many bytes past Jet2's pointer.
void set_lock_answer_shift(int shift);
// Every later D3DResource_Release answers this much more than Jet2's count.
void set_release_answer_shift(int shift);
// The resources a release destroyed (their last reference went).
const std::vector<const void*>& destroyed();
// The device layer's bound targets, as ResetSizes leaves them.
void set_bound_targets(void* colour, void* depth);
// Jet2's SetRenderTarget binds nothing while set: an answer check mode is to notice.
void set_render_target_ignored(bool ignored);
// `surface` is a level of `texture`, which has other references: what jet2game_take_parent answers and takes.
void set_level(void* surface, void* texture);
// What Jet2's HostWindowBar and HostHudBar answer, and what jet2game_bar answers (its target is in game_calls()).
void set_bars(float jet2s, float games);

// The jet2dev_ calls (on the device thread in thread mode) and the game's side (on the game thread).
const std::vector<Call>& device_calls();
const std::vector<Call>& game_calls();
std::vector<std::string> device_texts();
std::vector<std::string> device_lines();   // text and seen: what two runs are compared by

// What the game answers to HostCurrentDrawAction and HostDrawActionObject.
void set_draw_action(int action, void* vtable, void* object);

// ---- the frame (spec M30 section 12) --------------------------------------------------------------------------------
//
// jet2dev_present() stands for Jet2's Present. Its device part notes "present_device" in device_calls(); its game part
// notes "present_game" in game_calls(), copies the game's flags and, when it runs with the device part, the device's too.
// jet2dev_D3DDevice_Swap() runs both, unless its flags are 2.

// The game's menu and stage flags, which Present's game part copies, and its ticks (HostTicks).
void set_game_flags(bool menu, bool stage);
void set_ticks(unsigned long ticks);
// While held, Present's device part does not begin.
void hold_present(bool held);
// The device parts that have ended, and the FrameFlags records that have been played.
uint32_t device_parts_ended();
uint32_t frame_flags_played();
// The game part calls jet2_calls_wait_played(), as ApplyDisplaySettings does with settings pending, and keeps how many
// device parts had ended then.
void set_settings_pending(bool pending);
uint32_t device_parts_ended_at_settings();
// The game part waits up to two seconds for a device part to end: whether it saw one.
void set_game_part_waits_for_device(bool wait);
bool game_part_saw_the_device_part();
void set_tick_rate_pending(bool pending);
// The calls of jet2dev_D3DDevice_Swap, Jet2's whole function.
struct SwapCall {
    uint32_t flags;
    bool on_game_thread;
};
const std::vector<SwapCall>& swaps();
uint32_t phase_present_ends();   // the calls of jet2_phase_present_end()
// The calls of jet2_phase_first_draw(), and how many of them were made on the thread that called reset().
struct DrawMarks {
    uint32_t all, on_game_thread;
};
DrawMarks first_draw_marks();

uint64_t hash_of(const void* data, size_t bytes);             // FNV-1a 64
std::string bytes_text(const void* data, size_t bytes);       // " bytes=<hash>"
std::string hex_text(const void* pointer);                    // "0x..."

}  // namespace fake
