// The recorded entries and D3DDevice_GetTransform (spec M30-D1, D5): the names the game calls. Each records the call for
// the device thread, or makes it at once on the calling thread (inline and check mode, off the game thread, or a record
// too large for the ring). A recorded call that can draw sends the state words and the draw's action first.
//
// `return jet2dev_...;` in a void function makes the call and returns.
#include "entry_points.h"

#include <stdio.h>
#include <string.h>

#include <vector>

#include "../device/boost_picture.h"
#include "bone_transpose.h"
#include "buffers.h"
#include "device_layer.h"
#include "device_side.h"
#include "dynamic_draws.h"
#include "engine.h"
#include "game_side.h"
#include "mesh_records.h"
#include "records.h"
#include "recording.h"
#include "replay.h"
#include "sizes.h"

using namespace jet2::calls;

namespace {

// JET2_M61_MARK: whether a draw calls the phase mark only while the frame's first draw is waited for. It was called by
// every draw, 1168 times a frame for one mark: a function of another unit, whose samples in the capture m3320-street
// are 0.15 ms a frame on the two threads that call it (this one, and the device thread's playing of the draws).
jet2::ab::Switch mark_when_due("JET2_M61_MARK");
__attribute__((always_inline)) inline void mark_first_draw() {
    if (first_draw_due || !mark_when_due.on()) jet2_phase_first_draw();
}

// An index buffer's memory, as Jet2's SetIndices gives it to D3D__IndexData.
uint32_t* index_data_of(const void* resource) {
    return reinterpret_cast<uint32_t*>(resource_memory(resource_data(resource)));
}

// The game thread's copy of what SetStreamSource binds (spec M30-D13). A buffer bound above stream 0 is read by draws
// recorded by reference, so it is never dynamic.
void keep_stream_source(uint32_t stream, void* buffer, uint32_t stride) {
    if (mode() == Mode::Inline) return;
    if (stream != 0) {
        if (buffer) vertex_buffers().bound_above_stream_0(*vertex_buffers().facts(resource_data(buffer)));
        return;
    }
    GameCopies& copies = game_copies();
    copies.stream_buffer = buffer;
    copies.stream_stride = stride;
    copies.stream_data = buffer ? resource_data(buffer) : 0;
    copies.stream_facts = buffer ? vertex_buffers().facts(copies.stream_data) : nullptr;
}

// ---- the lookups of a mesh draw (jet2_draw_mesh, spec m48) ----------------------------------------------------------

// JET2_M48_MESH_CALL: whether the game's meshes are drawn with one call. Off, the game makes its three.
jet2::ab::Switch mesh_call("JET2_M48_MESH_CALL");
// JET2_M48_ONE_RECORD: whether a mesh is one record (DrawMesh) in the ring, or the three calls' own.
jet2::ab::Switch one_record("JET2_M48_ONE_RECORD");
MeshRecords s_meshes;

// The record of this pair of buffers, made anew if something may have changed since it was. Null when the vertex buffer
// is dynamic: such draws carry their vertices (spec M30-D13), which the calls' own path does.
const MeshRecord* mesh_record(void* vertices, void* indices) {
    const uint32_t generation = buffers_generation();
    MeshRecord& record = s_meshes.at(vertices);
    if (record.generation == generation && record.vertices == vertices && record.indices == indices) return &record;
    // marks the buffer drawn, as each draw of it would: a lock that turns it dynamic then waits, and bumps the word
    if (vertex_buffers().draw_is_copied(*vertex_buffers().facts(resource_data(vertices)))) return nullptr;
    record = {vertices, indices, resource_data(indices), generation};
    return &record;
}

// ---- draws from a dynamic buffer (spec M30-D13) ---------------------------------------------------------------------

// check mode's copy of a draw's indices and vertices, laid out as a record's tail. Only the game thread uses it.
std::vector<uint8_t> s_check_copy;

// The facts of stream 0's buffer, or null when it has none. Looked up again when the header's Data changed
// (XGSetVertexBufferHeader) or the facts were forgotten.
BufferFacts* stream_0_facts() {
    GameCopies& copies = game_copies();
    if (!copies.stream_buffer) return nullptr;
    const uint32_t data = resource_data(copies.stream_buffer);
    if (!copies.stream_facts || data != copies.stream_data) {
        copies.stream_data = data;
        copies.stream_facts = vertex_buffers().facts(data);
    }
    return copies.stream_facts;
}

// Whether the draw is to carry its vertices: it reads a dynamic buffer on stream 0. A buffer that is not dynamic is
// marked drawn.
bool draws_dynamic_buffer(uint32_t count) {
    if (mode() == Mode::Inline || count == 0) return false;
    BufferFacts* facts = stream_0_facts();
    return facts && vertex_buffers().draw_is_copied(*facts);
}

// Whether a copy of stream 0 is all the draw reads: the layout reads that stream alone, and it has a stride.
bool can_copy_vertices() {
    return game_copies().stream_stride != 0 && jet2dev_single_stream(game_copies().vertex_shader);
}

// A draw from a dynamic buffer that cannot carry its vertices: made by reference, on the game thread, once the device
// thread has played everything before it.
template <class Draw>
void draw_by_reference(void* caller, Draw draw) {
    wait_before_reference_draw();
    const UnnotedReads unnoted;
    const PlayedDraw played(caller);
    draw();
}

// DrawVertices from a dynamic buffer: the DrawVerticesUP of the same vertices, which fetches the same floats.
void draw_dynamic_vertices(uint32_t type, uint32_t first, uint32_t count, void* caller) {
    if (!can_copy_vertices())
        return draw_by_reference(caller, [&] { jet2dev_D3DDevice_DrawVertices(type, first, count); });
    const uint32_t stride = game_copies().stream_stride;
    const uint8_t* vertices = resource_memory(game_copies().stream_data + first * stride);
    const uint64_t bytes = uint64_t(count) * stride;
    if (mode() == Mode::Check) {   // the same draw at once, from a copy of the bytes (spec M30-D16)
        s_check_copy.assign(vertices, vertices + bytes);
        const PlayedDraw played(caller);
        jet2dev_D3DDevice_DrawVerticesUP(type, count, s_check_copy.data(), stride);
    } else if (!recorded(DrawVerticesUP{{}, type, count, stride, caller}, vertices, bytes)) {
        // too large for the ring: the device thread has played everything, so by reference as a large UP draw is
        const PlayedDraw played(caller);
        jet2dev_D3DDevice_DrawVertices(type, first, count);
        return;
    }
    count_copied_draw(bytes);
}

// The tail of a DrawIndexedVerticesUP: the indices counted from the lowest, then the vertices from there on.
void fill_indexed_tail(uint8_t* tail, const uint16_t* indices, uint32_t count, uint32_t lowest,
                       const uint8_t* vertices, uint64_t vertex_bytes) {
    rebase_indices(indices, count, lowest, reinterpret_cast<uint16_t*>(tail));
    memcpy(tail + padded_index_bytes(count), vertices, static_cast<size_t>(vertex_bytes));
}

// DrawIndexedVertices from a dynamic buffer: Jet2 fetches the vertices from the base plus the lowest index to the base
// plus the highest, and expands the indices less the lowest. The UP draw hands it those vertices and those indices.
void draw_dynamic_indexed(uint32_t type, uint32_t count, const void* indices, void* caller) {
    if (!can_copy_vertices())
        return draw_by_reference(caller, [&] { jet2dev_D3DDevice_DrawIndexedVertices(type, count, indices); });
    const uint16_t* given = static_cast<const uint16_t*>(indices);
    const IndexRange range = index_range(given, count);
    const uint32_t stride = game_copies().stream_stride;
    const uint32_t first = game_copies().base_vertex + range.lowest;
    const uint8_t* vertices = resource_memory(game_copies().stream_data + first * stride);
    const uint64_t index_bytes = padded_index_bytes(count);
    const uint64_t vertex_bytes = uint64_t(range.highest - range.lowest + 1) * stride;
    if (mode() == Mode::Check) {
        s_check_copy.resize(static_cast<size_t>(index_bytes + vertex_bytes));
        fill_indexed_tail(s_check_copy.data(), given, count, range.lowest, vertices, vertex_bytes);
        const PlayedDraw played(caller);
        jet2dev_D3DDevice_DrawIndexedVerticesUP(type, count, s_check_copy.data(), s_check_copy.data() + index_bytes,
                                                stride);
    } else {
        const DrawIndexedVerticesUP record{{}, type, count, stride, static_cast<uint32_t>(vertex_bytes), caller};
        uint8_t* tail = reserve_record(record.kType, &record, sizeof record, index_bytes + vertex_bytes);
        if (!tail) {   // too large for the ring, as a large UP draw
            const PlayedDraw played(caller);
            jet2dev_D3DDevice_DrawIndexedVertices(type, count, indices);
            return;
        }
        fill_indexed_tail(tail, given, count, range.lowest, vertices, vertex_bytes);
        commit_record();
    }
    count_copied_draw(uint64_t(count) * sizeof(uint16_t) + vertex_bytes);
}

// Said once: the boost keeps its two draws, and the state words that asked for them (boost_picture.h).
__attribute__((noinline)) void say_two_draws() {
    static bool said;
    if (said) return;
    said = true;
    char line[400];
    describe_two_draws(line, sizeof line);
    log_line(line);
}
}  // namespace

// The line of say_two_draws(): the state words the boost's question read, cut to the size of the line.
void jet2::calls::describe_two_draws(char* line, size_t size) {
    const uint32_t* rs = D3D__RenderState;
    int at = snprintf(line, size,
                      "calls: a boost keeps its two draws: blend 0x%x 0x%x 0x%x, alpha test %u 0x%x %u, "
                      "fog %u mode %u from 0x%08x to 0x%08x, depth %u 0x%x, stencil %u",
                      unsigned(rs[62]), unsigned(rs[63]), unsigned(rs[74]), unsigned(rs[60]), unsigned(rs[58]),
                      unsigned(rs[61]), unsigned(rs[82]), unsigned(rs[83]), unsigned(rs[84]), unsigned(rs[85]),
                      unsigned(rs[124]), unsigned(rs[57]), unsigned(rs[125]));
    for (unsigned stage = 0; stage < 3; stage++) {
        if (size_t(at) >= size) break;   // full: snprintf says what it would have written
        const uint32_t* s = D3D__TextureState[stage];
        at += snprintf(line + at, size - at, "; stage %u: colour %u (%x %x %x) alpha %u (%x %x %x) %u %u", stage,
                       unsigned(s[12]), unsigned(s[13]), unsigned(s[14]), unsigned(s[15]), unsigned(s[16]),
                       unsigned(s[17]), unsigned(s[18]), unsigned(s[19]), unsigned(s[21]), unsigned(s[28]));
    }
}

namespace {

// jet2_SetBonePalette() where there is no record to fill in place: off the game thread, in inline and check mode, and
// with a record too large for the ring.
__attribute__((noinline)) void send_bone_palette(int32_t first, const float* matrices, uint32_t registers) {
    float transposed[kConstantRegisters * 4];
    transpose_bones(transposed, matrices, registers);
    jet2dev_D3DDevice_SetVertexShaderConstant(first, transposed, registers);
}

}  // namespace

extern "C" {

void jet2_SetBonePalette(int32_t first, const float* matrices, uint32_t count) {
    if (first < -kConstantRegisterBias || first >= kConstantRegisters - kConstantRegisterBias) return;
    const uint32_t left = static_cast<uint32_t>(kConstantRegisters - kConstantRegisterBias - first);
    const uint32_t registers = count <= left / 4 ? count * 4 : left;   // what the calls of the loop would reach
    if (registers == 0) return;
    if (on_game_thread("jet2_SetBonePalette")) {
        // a record of its own: what was pending on these registers is overwritten by it
        held_constants.passed(static_cast<uint32_t>(first + kConstantRegisterBias), registers);
        const SetVertexShaderConstant record{{}, first, registers};
        uint8_t* tail = reserve_record(record.kType, &record, sizeof record, uint64_t(registers) * kRegisterBytes);
        if (tail) {
            transpose_bones(reinterpret_cast<float*>(tail), matrices, registers);
            return commit_record();
        }
    }
    send_bone_palette(first, matrices, registers);
}

// ---- draws --------------------------------------------------------------------------------------------------------
// noinline: their return address is the game's call, which the device layer's verifier names in its log.

__attribute__((noinline)) bool jet2_draw_mesh(void* vertices, void* indices, uint32_t stride, uint32_t type,
                                              uint32_t count, uint32_t first_index) {
    void* caller = __builtin_return_address(0);
    if (!mesh_call.on() || !is_game_thread() || mode() == Mode::Inline) return false;
    if (!vertices || !indices || count == 0) return false;   // the calls' own paths have their ways with these
    const MeshRecord* mesh = mesh_record(vertices, indices);
    if (!mesh) return false;
    // One record after the sync point, or the calls' records where the calls make them: the state words and the action
    // that the sync point sends touch neither the streams nor the indices, so the device layer has the same at the draw.
    const bool one = one_record.on() && mode() == Mode::Thread;

    // SetStreamSource(0, vertices, stride), the facts left to the next draw that asks for them (stream_0_facts)
    const bool new_stream = !(recorded_state.stream(0, vertices, 0, stride) && leaves_repeats_out());
    if (new_stream) {
        GameCopies& copies = game_copies();
        copies.stream_buffer = vertices;
        copies.stream_stride = stride;
        copies.stream_facts = nullptr;
        if (!one && !recorded(SetStreamSource{{}, 0, vertices, stride})) {
            jet2dev_D3DDevice_SetStreamSource(0, vertices, stride);
        }
    }
    // SetIndices(indices, 0)
    D3D__IndexData = reinterpret_cast<uint32_t*>(resource_memory(mesh->index_data));
    game_copies().base_vertex = 0;
    const bool new_indices = !(recorded_state.indices(indices, mesh->index_data, 0) && leaves_repeats_out());
    if (new_indices && !one && !recorded(SetIndices{{}, indices, 0})) jet2dev_D3DDevice_SetIndices(indices, 0);
    // DrawIndexedVertices: a vertex buffer with a record is not dynamic, so by reference
    const uint16_t* at = reinterpret_cast<const uint16_t*>(D3D__IndexData) + first_index;
    sync_point();
    mark_first_draw();
    if (one) {   // a record of a few words always fits the ring
        recorded(DrawMesh{{}, type, count, at, caller, new_stream ? vertices : nullptr, stride,
                          new_indices ? indices : nullptr});
        return true;
    }
    if (recorded(DrawIndexedVertices{{}, type, count, at, caller})) return true;
    const PlayedDraw draw(caller);
    jet2dev_D3DDevice_DrawIndexedVertices(type, count, at);
    return true;
}

__attribute__((noinline)) void D3DDevice_DrawVertices(uint32_t type, uint32_t first, uint32_t count) {
    void* caller = __builtin_return_address(0);
    if (!on_game_thread("D3DDevice_DrawVertices")) return jet2dev_D3DDevice_DrawVertices(type, first, count);
    sync_point();
    mark_first_draw();
    if (draws_dynamic_buffer(count)) return draw_dynamic_vertices(type, first, count, caller);
    if (recorded(DrawVertices{{}, type, first, count, caller})) return;
    const PlayedDraw draw(caller);
    jet2dev_D3DDevice_DrawVertices(type, first, count);
}

__attribute__((noinline)) void D3DDevice_DrawVerticesUP(uint32_t type, uint32_t count, const void* data,
                                                        uint32_t stride) {
    void* caller = __builtin_return_address(0);
    if (!on_game_thread("D3DDevice_DrawVerticesUP"))
        return jet2dev_D3DDevice_DrawVerticesUP(type, count, data, stride);
    sync_point();
    mark_first_draw();
    // the vertices are the caller's: a record holds a copy (spec M30-D8)
    if (recorded(DrawVerticesUP{{}, type, count, stride, caller}, data, uint64_t(count) * stride)) return;
    const PlayedDraw draw(caller);
    jet2dev_D3DDevice_DrawVerticesUP(type, count, data, stride);
}

__attribute__((noinline)) void D3DDevice_DrawIndexedVertices(uint32_t type, uint32_t count, const void* indices) {
    void* caller = __builtin_return_address(0);
    if (!on_game_thread("D3DDevice_DrawIndexedVertices"))
        return jet2dev_D3DDevice_DrawIndexedVertices(type, count, indices);
    sync_point();
    mark_first_draw();
    if (draws_dynamic_buffer(count)) return draw_dynamic_indexed(type, count, indices, caller);
    if (recorded(DrawIndexedVertices{{}, type, count, indices, caller})) return;
    const PlayedDraw draw(caller);
    jet2dev_D3DDevice_DrawIndexedVertices(type, count, indices);
}

__attribute__((noinline)) void D3DDevice_End(void) {
    void* caller = __builtin_return_address(0);
    if (!on_game_thread("D3DDevice_End")) return jet2dev_D3DDevice_End();
    sync_point();
    mark_first_draw();
    if (recorded(End{{}, caller})) return;
    const PlayedDraw draw(caller);
    jet2dev_D3DDevice_End();
}

void D3DDevice_Clear(uint32_t count, const void* rects, uint32_t flags, uint32_t colour, float z, uint32_t stencil) {
    if (!on_game_thread("D3DDevice_Clear"))
        return jet2dev_D3DDevice_Clear(count, rects, flags, colour, z, stencil);
    sync_point();
    const uint64_t rect_bytes = rects ? uint64_t(count) * kRectBytes : 0;
    if (recorded(Clear{{}, count, flags, colour, z, stencil, static_cast<uint32_t>(rect_bytes)}, rects, rect_bytes))
        return;
    jet2dev_D3DDevice_Clear(count, rects, flags, colour, z, stencil);
}

void HostEndScene(void) {
    if (!on_game_thread("HostEndScene")) return jet2dev_HostEndScene();
    sync_point();
    if (recorded(EndScene{{}})) return;
    jet2dev_HostEndScene();
}

// It only names the two pictures; the drawing is at the frame's end (device_patches.py BOOST), so no sync point.
void HostShrinkScene(void* from, void* to) {
    if (on_game_thread("HostShrinkScene") && recorded(ShrinkScene{{}, from, to})) return;
    jet2dev_HostShrinkScene(from, to);
}

static bool s_boost_programs = true;   // told at start-up by the renderer, read by the game thread

void jet2_calls_boost_programs(int held) {
    s_boost_programs = held != 0;
    if (!held) log_line("calls: the shader bank lacks the boost's programs: a boost keeps its two draws");
}

// The boost (game_patches.py): whether one draw makes the picture of the game's two, asked where the first is due.
// It reads the game's own state arrays, on the game thread, and is no record.
int HostBoostCheck(void) {
    if (!s_boost_programs) return -1;
    const int address = jet2::device::boost_bump_address(D3D__RenderState, D3D__TextureState);
    if (address < 0) say_two_draws();
    return address;
}

// The one draw, asked where the second quad is due: it draws with the state of that draw.
void HostBoostPicture(void* bump, void* ghost, void* scene, float fade, uint32_t alpha, const float* matrix,
                      float depth, uint32_t address) {
    if (!on_game_thread("HostBoostPicture"))
        return jet2dev_HostBoostPicture(bump, ghost, scene, fade, alpha, matrix, depth, address);
    sync_point();
    const BoostPicture record{{}, bump, ghost, scene, fade, alpha, depth, address,
                              {matrix[0], matrix[1], matrix[2], matrix[3]}};
    if (recorded(record)) return;
    jet2dev_HostBoostPicture(bump, ghost, scene, fade, alpha, matrix, depth, address);
}

// ---- immediate vertices --------------------------------------------------------------------------------------------

void D3DDevice_Begin(uint32_t type) {
    if (on_game_thread("D3DDevice_Begin") && recorded(Begin{{}, type})) return;
    jet2dev_D3DDevice_Begin(type);
}

void D3DDevice_SetVertexData2f(int32_t index, float a, float b) {
    if (on_game_thread("D3DDevice_SetVertexData2f")) {
        recorded_state.vertex_data_written();
        if (recorded(VertexData2f{{}, index, a, b})) return;
    }
    jet2dev_D3DDevice_SetVertexData2f(index, a, b);
}

void D3DDevice_SetVertexData4f(int32_t index, float a, float b, float c, float d) {
    if (on_game_thread("D3DDevice_SetVertexData4f")) {
        recorded_state.vertex_data_written();
        if (recorded(VertexData4f{{}, index, a, b, c, d})) return;
    }
    jet2dev_D3DDevice_SetVertexData4f(index, a, b, c, d);
}

// ---- state ---------------------------------------------------------------------------------------------------------

void D3DDevice_SetTransform(uint32_t state, const void* matrix) {
    if (!on_game_thread("D3DDevice_SetTransform")) return jet2dev_D3DDevice_SetTransform(state, matrix);
    // the matrix it has already, which the game says with every range of a mesh: the copy and the device layer keep it
    if (recorded_state.transform(state, matrix, kept_transform(state), compare_words_switch.on()) && leaves_repeats_out())
        return;
    keep_transform(state, matrix);
    if (!recorded(SetTransform{{}, state}, matrix, kMatrixBytes)) jet2dev_D3DDevice_SetTransform(state, matrix);
    // the game's culling reads what a projection widens before the replay would get there (spec M30-D5)
    jet2_SetTransform_game(state, matrix);
}

// The "game" class: Jet2 stores the matrices unchanged, so the game thread's copy is the same value.
void D3DDevice_GetTransform(uint32_t state, void* matrix) {
    if (!on_game_thread("D3DDevice_GetTransform")) return jet2dev_D3DDevice_GetTransform(state, matrix);
    copy_transform(state, matrix);
}

void D3DDevice_SetTexture(uint32_t stage, void* texture) {
    if (on_game_thread("D3DDevice_SetTexture")) {
        if (holds_textures() && stage < HeldTextures::kStages) return held_textures.hold(stage, texture);
        held_textures.drop(stage);
        if (recorded_state.texture(stage, texture) && leaves_repeats_out()) return;
        if (recorded(SetTexture{{}, stage, texture})) return;
    }
    jet2dev_D3DDevice_SetTexture(stage, texture);
}

void D3DDevice_SetStreamSource(uint32_t stream, void* buffer, uint32_t stride) {
    if (!on_game_thread("D3DDevice_SetStreamSource"))
        return jet2dev_D3DDevice_SetStreamSource(stream, buffer, stride);
    // a repeat leaves the game thread's copy as it is, and needs no look at the buffer's facts
    const uint32_t data = stream != 0 && buffer && mode() == Mode::Thread ? resource_data(buffer) : 0;
    if (recorded_state.stream(stream, buffer, data, stride) && leaves_repeats_out()) return;
    keep_stream_source(stream, buffer, stride);
    if (recorded(SetStreamSource{{}, stream, buffer, stride})) return;
    jet2dev_D3DDevice_SetStreamSource(stream, buffer, stride);
}

void D3DDevice_SetIndices(void* indices, uint32_t base) {
    if (!on_game_thread("D3DDevice_SetIndices")) return jet2dev_D3DDevice_SetIndices(indices, base);
    // the game reads D3D__IndexData in its next statement (spec M30-D5); the device layer sets its own copy
    D3D__IndexData = indices ? index_data_of(indices) : nullptr;
    game_copies().base_vertex = base;
    if (recorded_state.indices(indices, indices ? resource_data(indices) : 0, base) && leaves_repeats_out()) return;
    if (recorded(SetIndices{{}, indices, base})) return;
    jet2dev_D3DDevice_SetIndices(indices, base);
}

void D3DDevice_SetVertexShader(uint32_t handle) {
    if (!on_game_thread("D3DDevice_SetVertexShader")) return jet2dev_D3DDevice_SetVertexShader(handle);
    game_copies().vertex_shader = handle;
    // a program with constants of its own writes them as it is selected: after what is pending, and over what was held
    const bool loads_constants = (handle & 1) && held_constants.any_program_rows();
    if (loads_constants) {
        send_constants();
        held_constants.program_selected();
    }
    // the handle it has already, with no constants to load again: the device layer has nothing to do (recorded_state.h)
    if (recorded_state.vertex_shader(handle) && !loads_constants && leaves_shader_repeats_out()) return;
    if (recorded(SetVertexShader{{}, handle})) return;
    jet2dev_D3DDevice_SetVertexShader(handle);
}

void D3DDevice_SetVertexShaderConstant(int32_t index, const void* data, uint32_t count) {
    if (!on_game_thread("D3DDevice_SetVertexShaderConstant"))
        return jet2dev_D3DDevice_SetVertexShaderConstant(index, data, count);
    // as Jet2's: a first register outside the 192 does nothing, and a count past the last one is cut
    if (index < -kConstantRegisterBias || index >= kConstantRegisters - kConstantRegisterBias) return;
    const uint32_t registers_left = static_cast<uint32_t>(kConstantRegisters - kConstantRegisterBias - index);
    if (count > registers_left) count = registers_left;
    const uint32_t row = static_cast<uint32_t>(index + kConstantRegisterBias);
    if (holds_constants()) return held_constants.write(row, data, count);   // recorded before the next draw
    held_constants.passed(row, count);
    if (recorded(SetVertexShaderConstant{{}, index, count}, data, uint64_t(count) * kRegisterBytes)) return;
    jet2dev_D3DDevice_SetVertexShaderConstant(index, data, count);
}

void D3DDevice_SetShaderConstantMode(uint32_t mode) {
    if (on_game_thread("D3DDevice_SetShaderConstantMode") && recorded(SetShaderConstantMode{{}, mode})) return;
    jet2dev_D3DDevice_SetShaderConstantMode(mode);
}

int32_t D3DDevice_SetLight(uint32_t index, const void* light) {
    const uint32_t bytes = light ? kLightBytes : 0;
    if (!on_game_thread("D3DDevice_SetLight") || !recorded(SetLight{{}, index, bytes}, light, bytes))
        jet2dev_D3DDevice_SetLight(index, light);
    return 0;   // Jet2 answers S_OK, and the game reads it
}

int32_t D3DDevice_LightEnable(uint32_t index, int32_t enable) {
    if (!on_game_thread("D3DDevice_LightEnable") || !recorded(LightEnable{{}, index, uint32_t(enable)}))
        jet2dev_D3DDevice_LightEnable(index, enable);
    return 0;
}

void D3DDevice_SetMaterial(const void* material) {
    const uint32_t bytes = material ? kMaterialBytes : 0;
    if (on_game_thread("D3DDevice_SetMaterial") && recorded(SetMaterial{{}, bytes}, material, bytes)) return;
    jet2dev_D3DDevice_SetMaterial(material);
}

void D3DDevice_SetViewport(const void* viewport) {
    const uint32_t bytes = viewport ? kViewportBytes : 0;
    if (on_game_thread("D3DDevice_SetViewport") && recorded(SetViewport{{}, bytes}, viewport, bytes)) return;
    jet2dev_D3DDevice_SetViewport(viewport);
}

void HostBackdrop(int on) {
    if (on_game_thread("HostBackdrop") && recorded(Backdrop{{}, on})) return;
    jet2dev_HostBackdrop(on);
}

}  // extern "C"
