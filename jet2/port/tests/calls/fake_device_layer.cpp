#include "fake_device_layer.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include <atomic>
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

void wait_at_the_gate() {
    std::unique_lock<std::mutex> lock(s_gate_mutex);
    s_gate_opened.wait(lock, [] { return !s_draws_held; });
}

const void* s_read_memory = nullptr;   // what the next draws read
size_t s_read_bytes = 0;
int s_read_times = 0;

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
    call.seen = " | state=" + hex_text(fake::hash_of(call.words.data(), sizeof call.words)) +
                " action=" + std::to_string(action) + " vtable=" + fake::hex_text(vtable) +
                " object=" + fake::hex_text(jet2dev_HostDrawActionObject()) + " caller=" + fake::hex_text(call.caller);
    call.sequence = s_sequence++;
    call.on_game_thread = std::this_thread::get_id() == s_game_thread;
    s_device_calls.push_back(std::move(call));
}

uint64_t value_of(const void* pointer) { return reinterpret_cast<uintptr_t>(pointer); }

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
    memset(D3D__RenderState, 0, sizeof D3D__RenderState);
    memset(D3D__TextureState, 0, sizeof D3D__TextureState);
    D3D__IndexData = nullptr;
    memset(jet2dev_RenderState, 0, sizeof jet2dev_RenderState);
    memset(jet2dev_TextureState, 0, sizeof jet2dev_TextureState);
    jet2dev_IndexData = nullptr;
}

void hold_draws(bool held) {
    {
        std::lock_guard<std::mutex> lock(s_gate_mutex);
        s_draws_held = held;
    }
    s_gate_opened.notify_all();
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
    wait_at_the_gate();
    for (int i = 0; i < s_read_times; i++) jet2_calls_read(s_read_memory, s_read_bytes);
    note("D3DDevice_DrawVertices", {type, first, count});
}
void jet2dev_D3DDevice_DrawVerticesUP(uint32_t type, uint32_t count, const void* data, uint32_t stride) {
    note("D3DDevice_DrawVerticesUP", {type, count, stride}, data, size_t(count) * stride);
}
void jet2dev_D3DDevice_DrawIndexedVertices(uint32_t type, uint32_t count, const void* indices) {
    note("D3DDevice_DrawIndexedVertices", {type, count, value_of(indices)}, indices, size_t(count) * 2);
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
}
void jet2dev_D3DDevice_SetStreamSource(uint32_t stream, void* buffer, uint32_t stride) {
    note("D3DDevice_SetStreamSource", {stream, value_of(buffer), stride});
}
void jet2dev_D3DDevice_SetIndices(void* indices, uint32_t base) {
    // as Jet2's: the device layer's D3D__IndexData is the buffer's Data, its second word
    uint32_t data = 0;
    if (indices) memcpy(&data, static_cast<uint8_t*>(indices) + 4, sizeof data);
    jet2dev_IndexData = reinterpret_cast<uint32_t*>(uintptr_t(data));
    note("D3DDevice_SetIndices", {value_of(indices), base});
}
void jet2dev_D3DDevice_SetVertexShader(uint32_t handle) { note("D3DDevice_SetVertexShader", {handle}); }
void jet2dev_D3DDevice_SetVertexShaderConstant(int32_t index, const void* data, uint32_t count) {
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
void jet2dev_set_pixel_shader(const void* definition) {
    note("set_pixel_shader", {value_of(definition)});
}

// The game's half of SetTransform: called on the game thread, so it reads nothing of the device's.
void jet2_SetTransform_game(uint32_t state, const void* matrix) {
    fake::Call call;
    call.text = "SetTransform_game " + ::hex_text(state) + " " + fake::hex_text(matrix);
    call.words = {};
    call.caller = nullptr;
    call.sequence = s_sequence++;
    s_game_calls.push_back(std::move(call));
}

}  // extern "C"

// Jet2's four typed entries, C++ linkage.
void jet2dev_HostSetVSync(bool on) { note("HostSetVSync", {uint32_t(on)}); }
int jet2dev_HostMaxSamples() {
    note("HostMaxSamples", {});
    return 4;
}
void jet2dev_HostHdrChanged() { note("HostHdrChanged", {}); }
void jet2dev_HostHdrPeakChanged() { note("HostHdrPeakChanged", {}); }
