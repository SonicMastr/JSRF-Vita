#include "fake_device_layer.h"
#include "recording.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <initializer_list>
#include <mutex>
#include <thread>

#include "device_layer.h"
#include "device_side.h"
#include "game_side.h"
#include "sizes.h"

// ---- the game's side --------------------------------------------------------------------------------------------

extern "C" {
uint32_t D3D__RenderState[146];
uint32_t D3D__TextureState[4][32];
uint32_t* D3D__IndexData;
}

namespace {

std::vector<fake::Call> s_device_calls;   // written by the thread that runs the fake device layer
std::vector<fake::Call> s_game_calls;     // written by the game thread
std::atomic<int> s_sequence{0};
std::thread::id s_game_thread;

std::mutex s_gate_mutex;
std::condition_variable s_gate_opened;
bool s_draws_held = false;
bool s_present_held = false;   // Present's device part

void wait_at_the_gate(const bool& held) {
    std::unique_lock<std::mutex> lock(s_gate_mutex);
    s_gate_opened.wait(lock, [&held] { return !held; });
}

void set_gate(bool& gate, bool held) {
    {
        std::lock_guard<std::mutex> lock(s_gate_mutex);
        gate = held;
    }
    s_gate_opened.notify_all();
}

// The frame (spec M30 section 12). The game's values and copies are the game thread's; the device's copies belong to
// the thread that runs the device layer.
bool s_menu_value = false, s_stage_value = false;
bool s_game_menu = false, s_game_stage = false;
bool s_device_menu = false, s_device_stage = false;
unsigned long s_ticks = 0;
std::atomic<uint32_t> s_device_parts_ended{0};
std::atomic<uint32_t> s_frame_flags_played{0};
bool s_settings_pending = false;
uint32_t s_parts_at_settings = 0;
bool s_game_part_waits = false, s_game_part_saw = false;
bool s_tick_rate_pending = false;
std::vector<fake::SwapCall> s_swaps;
uint32_t s_phase_ends = 0;
fake::DrawMarks s_draw_marks{0, 0};

const void* s_read_memory = nullptr;   // what the next draws read
size_t s_read_bytes = 0;
int s_read_times = 0;

bool s_keep_vertices = false;
bool s_single_stream = true;
uint32_t s_single_stream_asked = 0;
int s_lock_answer_shift = 0;
const void* s_stream_buffer = nullptr;   // the fake device layer's stream 0 and base vertex
uint32_t s_stream_stride = 0;
uint32_t s_base_vertex = 0;

// The memory an XResource's Data, its second word, names.
uint8_t* memory_of(const void* resource) {
    uint32_t data;
    memcpy(&data, static_cast<const uint8_t*>(resource) + 4, sizeof data);
    return reinterpret_cast<uint8_t*>(uintptr_t(data));
}

int s_release_answer_shift = 0;
std::vector<const void*> s_destroyed;
void* s_colour = nullptr;   // the fake device layer's bound targets
void* s_depth = nullptr;
bool s_render_target_ignored = false;
void* s_level = nullptr;           // a surface that is a level of a texture, and that texture
void* s_level_texture = nullptr;
float s_jet2_bar = 0, s_game_bar = 0;
int s_skip_draw_answer = 0;

// Jet2's reference counting on an XResource's Common, its first word: AddRef adds one, Release takes one and destroys
// at the last. Both answer the new count.
uint32_t add_reference(void* resource) {
    uint32_t common;
    memcpy(&common, resource, sizeof common);
    common++;
    memcpy(resource, &common, sizeof common);
    return common & 0xFFFF;
}
uint32_t release_reference(void* resource) {
    if (!resource) return 0;
    uint32_t common;
    memcpy(&common, resource, sizeof common);
    if ((common & 0xFFFF) == 0) return 0;
    common--;
    memcpy(resource, &common, sizeof common);
    if ((common & 0xFFFF) == 0) s_destroyed.push_back(resource);
    return common & 0xFFFF;
}

// Jet2's bar, noted as a call of the device layer's.
float jet2_bar(const char* name);

int s_action = -1;   // the game's, set by the test on the game thread
void* s_vtable = nullptr;
void* s_object = nullptr;

std::string hex_text(uint64_t value) {
    char text[24];
    snprintf(text, sizeof text, "0x%" PRIx64, value);
    return text;
}

fake::DeviceWords device_words() {
    fake::DeviceWords words;
    memcpy(words.data(), jet2dev_RenderState, sizeof jet2dev_RenderState);
    memcpy(words.data() + jet2::calls::kRenderStateWords, jet2dev_TextureState, sizeof jet2dev_TextureState);
    return words;
}

// The fake's vertex shader constants, stored as Jet2's device layer stores them; every draw notes what they hold.
float s_registers[192][4];
void* s_textures[4];   // the stages' textures, as the draws see them

// One call of the fake device layer, with the scalars and the pointed-at bytes' hash.
void note(const char* name, std::initializer_list<uint64_t> scalars, const void* bytes = nullptr, size_t size = 0) {
    fake::Call call;
    call.text = name;
    for (uint64_t scalar : scalars) call.text += " " + hex_text(scalar);
    if (bytes) call.text += fake::bytes_text(bytes, size);
    call.words = device_words();
    void* vtable = nullptr;
    const int action = jet2dev_HostCurrentDrawAction(&vtable);
    call.caller = jet2_calls_draw_caller(nullptr);
    call.menu = s_device_menu;
    call.stage = s_device_stage;
    call.ticks = jet2_calls_ticks();
    const std::string registers = strstr(name, "Draw") || strcmp(name, "D3DDevice_End") == 0
                                      ? " constants=" + hex_text(fake::hash_of(s_registers, sizeof s_registers)) +
                                            " textures=" + hex_text(fake::hash_of(s_textures, sizeof s_textures))
                                      : "";
    call.seen = " | state=" + hex_text(fake::hash_of(call.words.data(), sizeof call.words)) +
                " action=" + std::to_string(action) + " vtable=" + fake::hex_text(vtable) +
                " object=" + fake::hex_text(jet2dev_HostDrawActionObject()) + " caller=" + fake::hex_text(call.caller) +
                " menu=" + std::to_string(call.menu) + " stage=" + std::to_string(call.stage) +
                " ticks=" + std::to_string(call.ticks) + registers;
    call.sequence = s_sequence++;
    call.on_game_thread = std::this_thread::get_id() == s_game_thread;
    s_device_calls.push_back(std::move(call));
}

// One call on the game's side.
void note_game(const std::string& text) {
    fake::Call call;
    call.text = text;
    call.words = {};
    call.caller = nullptr;
    call.sequence = s_sequence++;
    call.on_game_thread = std::this_thread::get_id() == s_game_thread;
    call.menu = call.stage = false;
    call.ticks = 0;
    s_game_calls.push_back(std::move(call));
}

uint64_t value_of(const void* pointer) { return reinterpret_cast<uintptr_t>(pointer); }

// Keeps the vertices of the draw just noted, in draw order: vertex(i) for each of its count.
template <class Vertex>
void keep_vertices(uint32_t count, uint32_t stride, Vertex vertex) {
    if (!s_keep_vertices) return;
    std::vector<uint8_t>& kept = s_device_calls.back().vertices;
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t* at = vertex(i);
        kept.insert(kept.end(), at, at + stride);
    }
}

uint64_t bits_of(float value) {
    uint32_t bits;
    memcpy(&bits, &value, sizeof bits);
    return bits;
}

}  // namespace

namespace fake {

void reset() {
    s_device_calls.clear();
    s_game_calls.clear();
    s_sequence = 0;
    s_game_thread = std::this_thread::get_id();
    hold_draws(false);
    set_draw_reads(nullptr, 0, 0);
    s_action = -1;
    s_vtable = s_object = nullptr;
    s_keep_vertices = false;
    memset(s_registers, 0, sizeof s_registers);
    memset(s_textures, 0, sizeof s_textures);
    s_single_stream = true;
    s_single_stream_asked = 0;
    s_lock_answer_shift = 0;
    s_release_answer_shift = 0;
    s_destroyed.clear();
    s_colour = s_depth = nullptr;
    s_render_target_ignored = false;
    s_level = s_level_texture = nullptr;
    s_jet2_bar = s_game_bar = 0;
    s_skip_draw_answer = 0;
    hold_present(false);
    s_menu_value = s_stage_value = s_game_menu = s_game_stage = s_device_menu = s_device_stage = false;
    s_ticks = 0;
    s_device_parts_ended = 0;
    s_frame_flags_played = 0;
    s_settings_pending = false;
    s_parts_at_settings = 0;
    s_game_part_waits = s_game_part_saw = false;
    s_tick_rate_pending = false;
    s_swaps.clear();
    s_phase_ends = 0;
    s_draw_marks = {0, 0};
    jet2::calls::first_draw_due = true;   // the fake's mark never clears it: every draw of a test makes one
    s_stream_buffer = nullptr;
    s_stream_stride = s_base_vertex = 0;
    memset(D3D__RenderState, 0, sizeof D3D__RenderState);
    memset(D3D__TextureState, 0, sizeof D3D__TextureState);
    D3D__IndexData = nullptr;
    memset(jet2dev_RenderState, 0, sizeof jet2dev_RenderState);
    memset(jet2dev_TextureState, 0, sizeof jet2dev_TextureState);
    jet2dev_IndexData = nullptr;
}

void hold_draws(bool held) { set_gate(s_draws_held, held); }
void hold_present(bool held) { set_gate(s_present_held, held); }

void set_game_flags(bool menu, bool stage) {
    s_menu_value = menu;
    s_stage_value = stage;
}
void set_ticks(unsigned long ticks) { s_ticks = ticks; }
uint32_t device_parts_ended() { return s_device_parts_ended; }
uint32_t frame_flags_played() { return s_frame_flags_played; }
void set_settings_pending(bool pending) { s_settings_pending = pending; }
uint32_t device_parts_ended_at_settings() { return s_parts_at_settings; }
void set_game_part_waits_for_device(bool wait) { s_game_part_waits = wait; }
bool game_part_saw_the_device_part() { return s_game_part_saw; }
void set_tick_rate_pending(bool pending) { s_tick_rate_pending = pending; }
const std::vector<SwapCall>& swaps() { return s_swaps; }
uint32_t phase_present_ends() { return s_phase_ends; }
DrawMarks first_draw_marks() { return s_draw_marks; }

void set_skip_draw_answer(int answer) { s_skip_draw_answer = answer; }
void keep_drawn_vertices(bool keep) { s_keep_vertices = keep; }
void set_single_stream(bool single) { s_single_stream = single; }
uint32_t single_stream_asked() { return s_single_stream_asked; }
void set_lock_answer_shift(int shift) { s_lock_answer_shift = shift; }
void set_release_answer_shift(int shift) { s_release_answer_shift = shift; }
const std::vector<const void*>& destroyed() { return s_destroyed; }
void set_bound_targets(void* colour, void* depth) {
    s_colour = colour;
    s_depth = depth;
}
void set_render_target_ignored(bool ignored) { s_render_target_ignored = ignored; }
void set_level(void* surface, void* texture) {
    s_level = surface;
    s_level_texture = texture;
}
void set_bars(float jet2s, float games) {
    s_jet2_bar = jet2s;
    s_game_bar = games;
}

void set_draw_reads(const void* memory, size_t bytes, int times) {
    s_read_memory = memory;
    s_read_bytes = bytes;
    s_read_times = times;
}

const std::vector<Call>& device_calls() { return s_device_calls; }
const std::vector<Call>& game_calls() { return s_game_calls; }

std::vector<std::string> device_texts() {
    std::vector<std::string> texts;
    for (const Call& call : s_device_calls) texts.push_back(call.text);
    return texts;
}

std::vector<std::string> device_lines() {
    std::vector<std::string> lines;
    for (const Call& call : s_device_calls) lines.push_back(call.text + call.seen);
    return lines;
}

void set_draw_action(int action, void* vtable, void* object) {
    s_action = action;
    s_vtable = vtable;
    s_object = object;
}

uint64_t hash_of(const void* data, size_t bytes) {
    const uint8_t* at = static_cast<const uint8_t*>(data);
    uint64_t hash = 0xcbf29ce484222325ull;
    for (size_t i = 0; i < bytes; i++) hash = (hash ^ at[i]) * 0x100000001b3ull;
    return hash;
}

std::string bytes_text(const void* data, size_t bytes) { return " bytes=" + ::hex_text(hash_of(data, bytes)); }

std::string hex_text(const void* pointer) { return ::hex_text(value_of(pointer)); }

}  // namespace fake

extern "C" {

int HostCurrentDrawAction(void** vtable) {
    *vtable = s_vtable;
    return s_action;
}

void* HostDrawActionObject(void) { return s_object; }

// ---- the device layer -------------------------------------------------------------------------------------------

void jet2dev_D3DDevice_DrawVertices(uint32_t type, uint32_t first, uint32_t count) {
    wait_at_the_gate(s_draws_held);
    for (int i = 0; i < s_read_times; i++) jet2_calls_read(s_read_memory, s_read_bytes);
    note("D3DDevice_DrawVertices", {type, first, count});
    if (s_stream_buffer)
        keep_vertices(count, s_stream_stride,
                      [&](uint32_t i) { return memory_of(s_stream_buffer) + size_t(first + i) * s_stream_stride; });
}
void jet2dev_D3DDevice_DrawVerticesUP(uint32_t type, uint32_t count, const void* data, uint32_t stride) {
    note("D3DDevice_DrawVerticesUP", {type, count, stride}, data, size_t(count) * stride);
    keep_vertices(count, stride,
                  [&](uint32_t i) { return static_cast<const uint8_t*>(data) + size_t(i) * stride; });
}
void jet2dev_D3DDevice_DrawIndexedVertices(uint32_t type, uint32_t count, const void* indices) {
    note("D3DDevice_DrawIndexedVertices", {type, count, value_of(indices)}, indices, size_t(count) * 2);
    if (s_stream_buffer)
        keep_vertices(count, s_stream_stride, [&](uint32_t i) {
            const uint32_t index = static_cast<const uint16_t*>(indices)[i];
            return memory_of(s_stream_buffer) + size_t(s_base_vertex + index) * s_stream_stride;
        });
}
void jet2dev_D3DDevice_DrawIndexedVerticesUP(uint32_t type, uint32_t count, const void* indices, const void* data,
                                             uint32_t stride) {
    note("D3DDevice_DrawIndexedVerticesUP", {type, count, stride}, indices, size_t(count) * 2);
    keep_vertices(count, stride, [&](uint32_t i) {
        return static_cast<const uint8_t*>(data) + size_t(static_cast<const uint16_t*>(indices)[i]) * stride;
    });
}
void jet2dev_D3DVertexBuffer_Lock(void* buffer, uint32_t offset, uint32_t, uint8_t** data, uint32_t) {
    note("D3DVertexBuffer_Lock", {value_of(buffer), offset});
    *data = memory_of(buffer) + offset + s_lock_answer_shift;
}
int jet2dev_single_stream(uint32_t handle) {
    s_single_stream_asked = handle;
    return s_single_stream;
}
void jet2dev_D3DDevice_Begin(uint32_t type) { note("D3DDevice_Begin", {type}); }
void jet2dev_D3DDevice_SetVertexData2f(int32_t index, float a, float b) {
    note("D3DDevice_SetVertexData2f", {uint32_t(index), bits_of(a), bits_of(b)});
}
void jet2dev_D3DDevice_SetVertexData4f(int32_t index, float a, float b, float c, float d) {
    note("D3DDevice_SetVertexData4f", {uint32_t(index), bits_of(a), bits_of(b), bits_of(c), bits_of(d)});
}
void jet2dev_D3DDevice_End(void) { note("D3DDevice_End", {}); }
void jet2dev_D3DDevice_SetTransform(uint32_t state, const void* matrix) {
    note("D3DDevice_SetTransform", {state}, matrix, jet2::calls::kMatrixBytes);
}
void jet2dev_D3DDevice_GetTransform(uint32_t state, void*) { note("D3DDevice_GetTransform", {state}); }
void jet2dev_D3DDevice_SetTexture(uint32_t stage, void* texture) {
    note("D3DDevice_SetTexture", {stage, value_of(texture)});
    if (stage < 4) s_textures[stage] = texture;
}
void jet2dev_D3DDevice_SetStreamSource(uint32_t stream, void* buffer, uint32_t stride) {
    if (stream == 0) {
        s_stream_buffer = buffer;
        s_stream_stride = stride;
    }
    note("D3DDevice_SetStreamSource", {stream, value_of(buffer), stride});
}
void jet2dev_D3DDevice_SetIndices(void* indices, uint32_t base) {
    // as Jet2's: the device layer's D3D__IndexData is the buffer's Data, its second word
    uint32_t data = 0;
    if (indices) memcpy(&data, static_cast<uint8_t*>(indices) + 4, sizeof data);
    jet2dev_IndexData = reinterpret_cast<uint32_t*>(uintptr_t(data));
    s_base_vertex = base;
    note("D3DDevice_SetIndices", {value_of(indices), base});
}
void jet2dev_D3DDevice_SetVertexShader(uint32_t handle) { note("D3DDevice_SetVertexShader", {handle}); }
void jet2dev_D3DDevice_SetVertexShaderConstant(int32_t index, const void* data, uint32_t count) {
    const int32_t first = index + 96;
    if (first >= 0 && first < 192) {
        const uint32_t rows = first + count > 192 ? 192 - first : count;
        memcpy(s_registers[first], data, size_t(rows) * 16);
    }
    note("D3DDevice_SetVertexShaderConstant", {uint32_t(index), count}, data, size_t(count) * 16);
}
void jet2dev_D3DDevice_SetShaderConstantMode(uint32_t mode) { note("D3DDevice_SetShaderConstantMode", {mode}); }
// The entries answer 0 themselves, whatever the device layer answers.
int32_t jet2dev_D3DDevice_SetLight(uint32_t index, const void* light) {
    note("D3DDevice_SetLight", {index}, light, jet2::calls::kLightBytes);
    return 5;
}
int32_t jet2dev_D3DDevice_LightEnable(uint32_t index, int32_t enable) {
    note("D3DDevice_LightEnable", {index, uint32_t(enable)});
    return 5;
}
void jet2dev_D3DDevice_SetMaterial(const void* material) {
    note("D3DDevice_SetMaterial", {}, material, jet2::calls::kMaterialBytes);
}
void jet2dev_D3DDevice_SetViewport(const void* viewport) {
    note("D3DDevice_SetViewport", {}, viewport, jet2::calls::kViewportBytes);
}
void jet2dev_D3DDevice_Clear(uint32_t count, const void* rects, uint32_t flags, uint32_t colour, float z,
                             uint32_t stencil) {
    note("D3DDevice_Clear", {count, flags, colour, bits_of(z), stencil}, rects,
         size_t(count) * jet2::calls::kRectBytes);
}
void jet2dev_HostBackdrop(int on) { note("HostBackdrop", {uint32_t(on)}); }
void jet2dev_HostEndScene(void) { note("HostEndScene", {}); }
void jet2dev_HostShrinkScene(void* from, void* to) { note("HostShrinkScene", {value_of(from), value_of(to)}); }
void jet2dev_HostBoostPicture(void* bump, void* ghost, void* scene, float fade, uint32_t alpha, const float* matrix,
                              float depth, uint32_t address) {
    note("HostBoostPicture",
         {value_of(bump), value_of(ghost), value_of(scene), bits_of(fade), alpha, bits_of(depth), address}, matrix,
         4 * sizeof(float));
}
void jet2dev_set_pixel_shader(const void* definition) {
    note("set_pixel_shader", {value_of(definition)});
}

// The game's half of SetTransform: called on the game thread, so it reads nothing of the device's.
void jet2_SetTransform_game(uint32_t state, const void* matrix) {
    note_game("SetTransform_game " + ::hex_text(state) + " " + fake::hex_text(matrix));
}

// Jet2's Present, in its two parts (spec M30-D18). The device part draws with the flags of the frame before: the game
// part computes this frame's after it, or, when it runs alone, FrameFlags carries them over.
void jet2dev_present(int parts) {
    if (parts & JET2_PRESENT_DEVICE) {
        wait_at_the_gate(s_present_held);
        note("present_device", {});
    }
    if (parts & JET2_PRESENT_GAME) {
        note_game("present_game");
        s_game_menu = s_menu_value;
        s_game_stage = s_stage_value;
        if (parts & JET2_PRESENT_DEVICE) {
            s_device_menu = s_game_menu;
            s_device_stage = s_game_stage;
        }
        if (s_settings_pending) {
            jet2_calls_wait_played();
            s_parts_at_settings = s_device_parts_ended;
        }
        if (s_game_part_waits) {
            for (int i = 0; i < 2000 && s_device_parts_ended == 0; i++)
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            s_game_part_saw = s_device_parts_ended != 0;
        }
    }
    if (parts & JET2_PRESENT_DEVICE) s_device_parts_ended++;
}
void jet2dev_frame_flags(int menu, int stage) {
    s_device_menu = menu != 0;
    s_device_stage = stage != 0;
    s_frame_flags_played++;
}
void jet2game_frame_flags(int* menu, int* stage) {
    *menu = s_game_menu;
    *stage = s_game_stage;
}
int jet2game_tick_rate_pending(void) { return s_tick_rate_pending; }

uint32_t D3DResource_AddRef(void* resource) { return add_reference(resource); }   // Jet2's own, under its name
uint32_t jet2dev_D3DResource_Release(void* resource) {
    note("D3DResource_Release", {value_of(resource)});
    return release_reference(resource) + s_release_answer_shift;
}
// As Jet2's: the targets change and their references with them.
void jet2dev_D3DDevice_SetRenderTarget(void* colour, void* depth) {
    note("D3DDevice_SetRenderTarget", {value_of(colour), value_of(depth)});
    if (s_render_target_ignored) return;
    if (colour && colour != s_colour) {
        add_reference(colour);
        void* old = s_colour;
        s_colour = colour;
        if (old) release_reference(old);
    }
    if (depth != s_depth) {
        if (depth) add_reference(depth);
        void* old = s_depth;
        s_depth = depth;
        if (old) release_reference(old);
    }
}
void jet2dev_bind_targets(void* colour, void* depth) {
    note("bind_targets", {value_of(colour), value_of(depth)});
    s_colour = colour;
    s_depth = depth;
}
void jet2dev_bound_targets(void** colour, void** depth) {
    *colour = s_colour;
    *depth = s_depth;
}
// The parent of the one surface the test named, once.
void* jet2game_take_parent(void* surface) {
    if (!surface || surface != s_level) return nullptr;
    s_level = nullptr;
    return s_level_texture;
}
// The game thread calls it, so it is logged on the game's side.
float jet2game_bar(const void* colour, int hud) {
    note_game("game_bar " + fake::hex_text(colour) + " " + ::hex_text(uint64_t(hud)));
    return s_game_bar;
}
// Jet2's Swap: the whole of Present, unless the flags are 2.
void jet2dev_D3DDevice_Swap(uint32_t flags) {
    s_swaps.push_back(fake::SwapCall{flags, std::this_thread::get_id() == s_game_thread});
    if (flags != 2) jet2dev_present(JET2_PRESENT_BOTH);
}
// Jet2's HostSkipDraw runs on the game thread while the device thread may be playing: the game's side.
int jet2dev_HostSkipDraw(void) {
    note_game("HostSkipDraw");
    return s_skip_draw_answer;
}
float jet2dev_HostWindowBar(void) { return jet2_bar("HostWindowBar"); }
float jet2dev_HostHudBar(void) { return jet2_bar("HostHudBar"); }

}  // extern "C"

namespace {

float jet2_bar(const char* name) {
    note(name, {});
    return s_jet2_bar;
}

}  // namespace

// The game's ticks and the phase mark at the present's end (C++ linkage, as Jet2's and device/hooks.cpp's).
unsigned long HostTicks() { return s_ticks; }
void jet2_phase_present_end(void) { s_phase_ends++; }
void jet2_phase_first_draw(void) {
    s_draw_marks.all++;
    if (std::this_thread::get_id() == s_game_thread) s_draw_marks.on_game_thread++;
}

// Jet2's four typed entries, C++ linkage.
void jet2dev_HostSetVSync(bool on) { note("HostSetVSync", {uint32_t(on)}); }
int jet2dev_HostMaxSamples() {
    note("HostMaxSamples", {});
    return 4;
}
void jet2dev_HostHdrChanged() { note("HostHdrChanged", {}); }
void jet2dev_HostHdrPeakChanged() { note("HostHdrPeakChanged", {}); }
