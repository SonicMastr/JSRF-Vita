// The call engine (spec M30): start and stop, the game thread's sync point, and what the patched device layer and the
// hooks call (device_side.h).
#include "engine.h"

#include <stdio.h>
#include <string.h>

#include <atomic>
#include <mutex>
#include <vector>

#include "device_layer.h"
#include "device_side.h"
#include "game_side.h"
#include "platform.h"
#include "recording.h"
#include "replay.h"
#include "sizes.h"
#include "state_words.h"
#include "waiting_names.h"

namespace jet2::calls {

StackBounds game_stack = {0, 0};

namespace {

// The draw's action as last sent to the device layer (spec M30-D6).
struct DrawAction {
    int32_t action = -1;
    void* vtable = nullptr;
    void* object = nullptr;
    bool operator==(const DrawAction& other) const {
        return action == other.action && vtable == other.vtable && object == other.object;
    }
};

Platform* s_platform = nullptr;
Mode s_mode = Mode::Inline;
StateShadow s_shadow;
DrawAction s_sent_action;
uint8_t s_transforms[kTransforms][kMatrixBytes];   // the game thread's copy (spec M30-D5)
Counters s_counters;

// the calls off the game thread, each name logged once
std::atomic<const char*> s_called_before_start{nullptr};
std::mutex s_off_thread_mutex;
std::vector<const char*> s_off_thread_logged;

void send_state_words(uint32_t first, const uint32_t* values, uint32_t count) {
    s_counters.state_words += count;
    s_counters.state_word_runs++;
    const StateWords record{{}, static_cast<uint16_t>(first), static_cast<uint16_t>(count)};
    if (recorded(record, values, count * sizeof(uint32_t))) return;
    apply_state_words(first, values, count, jet2dev_RenderState, &jet2dev_TextureState[0][0]);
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

// The device's initial state is in the game's arrays (InitState): into the device's arrays at once, whatever the mode,
// and the game thread's transforms become identity, as InitState makes the device layer's.
void take_initial_state() {
    s_shadow.flush(D3D__RenderState, &D3D__TextureState[0][0],
                   [](uint32_t first, const uint32_t* values, uint32_t count) {
                       apply_state_words(first, values, count, jet2dev_RenderState, &jet2dev_TextureState[0][0]);
                   });
    const float identity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    static_assert(sizeof identity == kMatrixBytes, "a matrix is sixteen floats");
    for (auto& transform : s_transforms) memcpy(transform, identity, kMatrixBytes);
}

}  // namespace

void start(const Options& options, Platform* platform) {
    s_platform = platform;
    s_mode = Mode::Inline;
    static_cast<void>(options);   // the other modes come next
    // the shadow is what the device's arrays hold now, and nothing has been sent
    s_shadow.assume(jet2dev_RenderState, &jet2dev_TextureState[0][0]);
    s_sent_action = DrawAction{};
    reset_played();
    memset(s_transforms, 0, sizeof s_transforms);
    s_counters = Counters{};
    s_off_thread_logged.clear();
    game_stack = platform->current_stack();
    if (const char* name = s_called_before_start.exchange(nullptr)) log_off_game_thread(name);
}

void stop() {
    game_stack = {0, 0};
    s_platform = nullptr;
    s_mode = Mode::Inline;
}

Mode mode() { return s_mode; }

const Counters& counters() { return s_counters; }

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

void sync_point() {
    s_shadow.flush(D3D__RenderState, &D3D__TextureState[0][0], send_state_words);
    send_draw_action();
}

bool write_record(RecordType, const void*, uint32_t, const void*, uint64_t) {
    return false;   // inline mode: the caller makes the call
}

void keep_transform(uint32_t state, const void* matrix) {
    if (state < kTransforms) memcpy(s_transforms[state], matrix, kMatrixBytes);
}

void copy_transform(uint32_t state, void* matrix) {
    if (state < kTransforms) memcpy(matrix, s_transforms[state], kMatrixBytes);
}

}  // namespace jet2::calls

// ---- what the patched device layer and the hooks call (device_side.h) -----------------------------------------------

using namespace jet2::calls;

extern "C" {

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

void jet2_calls_read(const void*, size_t) {}

void jet2_calls_before_announcement(void) {}

void jet2_calls_enter_waiting(uint32_t index) {
    if (!on_game_thread(kJet2WaitingNames[index])) return;
    sync_point();
}

}  // extern "C"
