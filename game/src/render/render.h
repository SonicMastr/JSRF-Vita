#pragma once
// The game's renderer library: the device wrapper and its render objects, one source file at 0x0014D000-0x0016C000
// (spec M20, plan batch B2, which takes 0x00154000-0x0015A000; the other windows add their own files here). It wraps
// the XDK's Direct3D 8 functions (the implicit device, D3D_*): its objects call the XDK by address through the
// guest-call registry (spec M20-D3), and call each other's virtual methods through it (spec M20-D2).
//
// The objects the code in this window works on:
// - the render device at [0x00265110] (vtable 0x001E1xxx): the game's COM-style wrapper. Its methods are stdcall with
//   the device as the first stack argument, as every virtual method here is. Slots used so far: +0x24 (a state
//   record's address), +0x6C (a state set), +0x74 (a stage matrix), +0x88 and +0x8C (two floats), +0xD8 (a buffer
//   create), +0x150 (a stage mode set);
// - the primitive batches (vtables 0x001E1108, 0x001E1170 and 0x001E11D8): a vertex buffer, an index buffer, a vertex
//   shader and the counts of one draw; their methods draw it;
// - the statistics block at [0x002650EC], which every draw adds to.
#include <xmem/guest.h>

#include "game/render_sink.h"

#include <cstddef>
#include <cstdint>

namespace game::render {

// E_INVALIDARG, E_NOINTERFACE and E_OUTOFMEMORY, the HRESULTs the library returns.
constexpr uint32_t kInvalidArgument = 0x80070057;
constexpr uint32_t kNoInterface = 0x80004002;
constexpr uint32_t kOutOfMemory = 0x8007000E;

// --- Globals ---

constexpr xmem::GuestAddr kDevicePointer = 0x00265110;      // the render device's address
constexpr xmem::GuestAddr kStatisticsPointer = 0x002650EC;  // the statistics block's address
constexpr xmem::GuestAddr kStageModes = 0x002650F0;         // dword per texture stage: the mode set last (eight)
constexpr xmem::GuestAddr kIndexDataShadow = 0x0019DED4;    // D3D's shadow of the index data address (SetIndices)
constexpr xmem::GuestAddr kVertexShaderBlocked = 0x00264C18;    // nonzero: SetVertexShader is not called
constexpr xmem::GuestAddr kCurrentVertexShader = 0x00264C1C;    // the shader the last SetVertexShader call set
constexpr xmem::GuestAddr kIdentityMatrix = 0x0022E700;     // the identity 4x4 matrix
constexpr xmem::GuestAddr kViewTransformCopy = 0x00264EF8;  // the 4x4 matrix the last view transform was set from

// The statistics block: its first eight bytes are not read here.
struct Statistics {
    uint8_t unknown_0x00[8];
    uint32_t primitives;   // +0x08: the primitives drawn
    uint32_t draws;        // +0x0C: the draw calls made
};
static_assert(offsetof(Statistics, primitives) == 0x08 && offsetof(Statistics, draws) == 0x0C,
              "0x00155F40 and the draw methods add at +8 and +0xC");

// --- The XDK functions the library calls (symbols/xdk.csv), all stdcall ---

namespace xdk {
constexpr xmem::GuestAddr kSetTransform = 0x0018CC60;
constexpr xmem::GuestAddr kSetViewport = 0x0018DAA0;
constexpr xmem::GuestAddr kSetTexture = 0x0018DF10;
constexpr xmem::GuestAddr kSetIndices = 0x0018E090;
constexpr xmem::GuestAddr kSetStreamSource = 0x001900D0;
constexpr xmem::GuestAddr kSetVertexShader = 0x00190490;
constexpr xmem::GuestAddr kSetVertexShaderConstant = 0x001905F0;
constexpr xmem::GuestAddr kDrawVertices = 0x00199300;
constexpr xmem::GuestAddr kDrawIndexedVertices = 0x001993A0;
constexpr xmem::GuestAddr kVertexBufferLock = 0x001997C0;
}  // namespace xdk

// D3DPRIMITIVETYPE as the Xbox numbers it.
constexpr uint32_t kPointList = 1, kLineList = 2, kLineStrip = 4, kTriangleList = 5, kTriangleStrip = 6,
                   kQuadList = 8;

// --- Matrices ---

// A 4x4 matrix as sixteen dwords: the library moves matrices without doing arithmetic on them.
struct Matrix4 {
    uint32_t cell[16];
};
static_assert(sizeof(Matrix4) == 0x40, "sixteen dwords");

// 0x00154250, fastcall of the matrix (a thiscall with no stack argument): transposes it in place, swapping the six
// pairs of cells that mirror each other across the diagonal. Void; the original leaves two of the swapped cells in
// EAX and EDX.
void transpose_matrix(Matrix4* matrix);

// 0x00154360, thiscall (RET 4): copies the matrix [[self + 0x64]] to `out` cell by cell (reading the pointer chain
// again for each cell, as the original does), then transposes `out`. Void.
void copy_transposed_transform(xmem::GuestAddr self, Matrix4* out);

// 0x00154420, stdcall (RET 0xC; the vtable slot 0x001E0F6C): set a transform. `state` is the D3D transform type and
// `matrix` the guest address of a matrix: -1 means the matrix the object at [self + 0x64] points to, 0 the identity
// matrix (0x0022E700). For state 1 (the view transform) the matrix is also copied to 0x00264EF8. Returns 0.
// Lockstep-only: it sets the D3D device's transform.
uint32_t set_transform(xmem::GuestAddr self, uint32_t state, xmem::GuestAddr matrix);

// --- Forwarders to the device's state setter ---

// The device's slot 0x6C sets a state by number (draw_record calls it with 6 and -1). Two wrappers of the object whose
// vtable is at 0x001E0F68 (slots +8 and +0xC) add a bias to the number and tail-jump to it with the object as the
// device: the callee pops the three stack dwords, so they are stdcall (RET 0xC) rows with no RET of their own.
// 0x00154520: number + 6. 0x00154540: number + 2. Each returns what the slot returns.
uint32_t forward_state_plus_6(xmem::GuestAddr self, uint32_t number, uint32_t value);
uint32_t forward_state_plus_2(xmem::GuestAddr self, uint32_t number, uint32_t value);

// --- The primitive batch ---

// A batch of primitives the library draws, for the three vtables 0x001E1108, 0x001E1170 and 0x001E11D8 (same methods).
struct PrimitiveBatch {
    xmem::GuestAddr vtable;          // +0x00
    xmem::GuestAddr vertex_buffer;   // +0x04: the D3D vertex buffer
    xmem::GuestAddr index_buffer;    // +0x08: the D3D index buffer (indexed draws)
    uint32_t vertex_shader;          // +0x0C: the shader handle 0x00155B40 sets
    uint32_t stride;                 // +0x10: bytes per vertex
    uint32_t vertex_count;           // +0x14: the vertices the "all" draws send
    uint32_t strip_index_count;      // +0x18: the indices 0x00155F90 sends
    uint32_t list_triangle_count;    // +0x1C: the triangles 0x00155EF0 sends
};
static_assert(offsetof(PrimitiveBatch, vertex_buffer) == 0x04 && offsetof(PrimitiveBatch, index_buffer) == 0x08 &&
                  offsetof(PrimitiveBatch, vertex_shader) == 0x0C && offsetof(PrimitiveBatch, stride) == 0x10 &&
                  offsetof(PrimitiveBatch, vertex_count) == 0x14 &&
                  offsetof(PrimitiveBatch, strip_index_count) == 0x18 &&
                  offsetof(PrimitiveBatch, list_triangle_count) == 0x1C,
              "the fields 0x00155B20-0x00156030 read");

// 0x00155B20 (stdcall RET 8): SetStreamSource(stream, vertex_buffer, stride). Returns 0.
uint32_t set_stream_source(xmem::GuestAddr self, uint32_t stream);
// 0x00155B40 (stdcall RET 4): sets the batch's vertex shader unless it is already the current one; 1 when
// 0x00264C18 blocks it, else 0.
uint32_t set_vertex_shader(xmem::GuestAddr self);

// The draws. Each adds the primitives it sends to the statistics' +8 and 1 to +0xC, then makes its D3D call, and
// returns 0. "all" draws take the count from the batch, "n" ones from their argument. All stdcall, `self` first.
// Lockstep-only: they draw.
uint32_t draw_triangle_strip_all(xmem::GuestAddr self);               // 0x00155B80 (RET 4): strip of vertex_count
uint32_t draw_triangle_list_all(xmem::GuestAddr self);                // 0x00155BC0 (RET 4): vertex_count / 3 triangles
uint32_t draw_triangle_strip_n(xmem::GuestAddr self, uint32_t n);     // 0x00155C00 (RET 8): n triangles
uint32_t draw_triangle_list_n(xmem::GuestAddr self, uint32_t n);      // 0x00155C30 (RET 8)
uint32_t draw_quad_list_all(xmem::GuestAddr self);                    // 0x00155C70 (RET 4): vertex_count / 4 quads
uint32_t draw_quad_list_n(xmem::GuestAddr self, uint32_t n);          // 0x00155CB0 (RET 8)
uint32_t draw_line_strip_all(xmem::GuestAddr self);                   // 0x00155CE0 (RET 4)
uint32_t draw_line_list_all(xmem::GuestAddr self);                    // 0x00155D20 (RET 4)
uint32_t draw_point_list_all(xmem::GuestAddr self);                   // 0x00155D60 (RET 4)
uint32_t draw_line_strip_n(xmem::GuestAddr self, uint32_t n);         // 0x00155DA0 (RET 8)
uint32_t draw_line_list_n(xmem::GuestAddr self, uint32_t n);          // 0x00155DD0 (RET 8)
uint32_t draw_point_list_n(xmem::GuestAddr self, uint32_t n);         // 0x00155E00 (RET 8)
// The indexed draws send the index buffer the batch holds, over the index data D3D remembers at 0x0019DED4.
uint32_t draw_indexed_list_all(xmem::GuestAddr self);                 // 0x00155EF0 (RET 4): list_triangle_count
uint32_t draw_indexed_strip_all(xmem::GuestAddr self);                // 0x00155F90 (RET 4): strip_index_count indices
uint32_t draw_indexed_list_n(xmem::GuestAddr self, uint32_t n, uint32_t start);    // 0x00155F40 (RET 0xC)
uint32_t draw_indexed_strip_n(xmem::GuestAddr self, uint32_t n, uint32_t start);   // 0x00155FE0 (RET 0xC)

// 0x00155E30 (stdcall RET 0xC): D3DVertexBuffer_Lock(vertex_buffer, 0, 0, data, flags). Returns 0.
uint32_t lock_vertex_buffer(xmem::GuestAddr self, uint32_t data, uint32_t flags);

// 0x00156030 (stdcall RET 0xC: three stack dwords, the third unused): stores the dword at [index_buffer + 4] to
// `out`. Returns 0.
uint32_t read_index_buffer_word(xmem::GuestAddr self, xmem::GuestAddr out, uint32_t unused);

// --- Texture stages (the device's slots +0x74 and +0x150) ---

// 0x00159860 (stdcall RET 8): forgets stage `stage`'s mode: stores 0 in 0x002650F0[stage] and calls the device's slot
// 0x150 with (stage, 0). Returns the slot's EAX.
uint32_t clear_stage_mode(xmem::GuestAddr self, uint32_t stage);
// 0x00159700 (stdcall RET 0xC): stores `mode` in 0x002650F0[stage] and (modes 0-8) calls slot 0x150 with the stage and
// the mode's constant (a tail jump in the original); E_INVALIDARG for a larger mode, after storing it.
uint32_t set_stage_mode(xmem::GuestAddr self, uint32_t stage, uint32_t mode);
// 0x00159890 (stdcall RET 0xC): sets stage `stage`'s texture matrix by the mode stored at 0x002650F0[stage] (1-8; any
// other value returns that value minus one without a call): builds the 2x4 block at 0x0022E9C0 from `matrix` (and for
// modes 4 and 5 the device's state record 7 and 8) and calls slot 0x74 with it, or for mode 8 with `matrix` itself.
uint32_t set_stage_matrix(xmem::GuestAddr self, uint32_t stage, xmem::GuestAddr matrix);

// --- Vertex shader constants (0x0014DB70) ---

constexpr xmem::GuestAddr kRenderContextPointer = 0x002650D8;   // the object whose slot +0x68 gets a matrix, +0x64 holds
                                                                // the pointer chain to the world matrix
constexpr xmem::GuestAddr kConstantStaging = 0x00264C60;        // the 16 bytes (or four registers) staged for D3D
constexpr xmem::GuestAddr kConstantPlaneA = 0x00264D28;         // four vectors the shader constants are made from
constexpr xmem::GuestAddr kConstantPlaneB = 0x00264D38;
constexpr xmem::GuestAddr kConstantPlaneC = 0x00264D08;
constexpr xmem::GuestAddr kConstantPlaneD = 0x00264D18;
constexpr xmem::GuestAddr kLightBlockPointer = 0x00264D48;      // the block kind 0x100 and 0x200 read

// 0x0014DB70 (stdcall RET 0x10: self, first register, data, kind; the object is not read): sets vertex shader
// constants from the render context. A non-zero `data` is passed to D3D as is with `kind` as the register count. A zero
// `data` builds the constants named by `kind` (1-7 matrices from the context's slot +0x68, 2 the transposed world
// matrix, 0x10-0x80 and 0x1000-0x6000 vectors made from the world matrix, 0x100 and 0x200 the light block), and
// anything else returns E_INVALIDARG. Returns 0 or E_INVALIDARG. Lockstep-only: it sets device constants.
uint32_t set_vertex_constants(xmem::GuestAddr self, uint32_t first_register, xmem::GuestAddr data, uint32_t kind);


// --- Frustum tests (0x00153B70, 0x00153C50) ---

// 0x00153B70 (fastcall of the sphere): tests a bounding sphere (x, y, depth, radius at +0, +4, +8, +0xC; floats)
// against the view frustum's four side planes (the factors at 0x00264E78-0x00264E94) and the near plane at
// 0x0022E6AC: 0 when it is outside, 2 when it reaches the near plane, 1 when it is entirely in front of it.
uint32_t sphere_visibility(const float* sphere);

// 0x00153C50 (stdcall RET 8: self, sphere; the vtable slot 0x001E0F9C): 0 when the sphere's depth range misses
// [0x0022E6AC, 0x0022E6B0), otherwise sphere_visibility.
uint32_t sphere_in_view(xmem::GuestAddr self, xmem::GuestAddr sphere);

// --- Device state wrappers ---

constexpr xmem::GuestAddr kTextureTableCount = 0x00264F70;     // the entries in the texture table (signed)
constexpr xmem::GuestAddr kTextureTable = 0x00264F68;          // pointer to the table of D3D textures
constexpr xmem::GuestAddr kSamplerDirtyMask = 0x0019DED8;      // D3D's dirty bits of the sampler shadows, one per stage
constexpr xmem::GuestAddr kSamplerShadows = 0x0019DEE0;        // 0x80 bytes a stage; the three address modes at +0, +4, +8
constexpr xmem::GuestAddr kTransformShadowCopy = kViewTransformCopy;
constexpr xmem::GuestAddr kSetVertexShaderRecordSlot = 0x00264C18;

// 0x0014FDE0 (stdcall RET 0xC): SetTexture(stage, table[index]) with the table at [0x00264F68], or SetTexture(stage, 0)
// for index -1; E_INVALIDARG when the (signed) index is not below the table's count at 0x00264F70. Returns 0.
uint32_t set_texture_by_index(xmem::GuestAddr self, uint32_t stage, int32_t index);

// 0x00150170 (stdcall RET 0xC): sets the three address modes of sampler `stage` in D3D's shadow and marks it dirty.
// `mode` (its bits 8-10 ignored): 0 -> 3, 1 -> 1, 2 -> 2; any other value is E_INVALIDARG. Returns 0.
uint32_t set_stage_addressing(xmem::GuestAddr self, uint32_t stage, uint32_t mode);

// 0x001542A0 (stdcall RET 0x10): the transform of D3D type `type` into `out` (the copy at 0x00264EF8 for type 1,
// D3DDevice_GetTransform otherwise), transposed in place when `transpose` is non-zero. Returns 0.
uint32_t get_transform(xmem::GuestAddr self, uint32_t type, xmem::GuestAddr out, uint32_t transpose);
constexpr xmem::GuestAddr kGetTransformEntry = 0x001542A0;   // the render manager's slot +0x68

// 0x0014D9F0 (stdcall RET 4): copies +0xC of the shader record to the context's +0x68, stores its +4 in both
// 0x00264C18 and 0x00264C1C and calls SetVertexShader(+4). Returns 0.
uint32_t set_shader_record(xmem::GuestAddr record);
// 0x0014DA20 (stdcall RET 4, the argument unused): clears 0x00264C18. Returns the (unread) EAX of its caller; the row
// returns 0.
void clear_shader_block(xmem::GuestAddr unused);

// --- Keyframe pairs (0x0015F3D0-0x0015F4C0) ---

// A keyframe cursor (the object at [owner + 0x44]): `count`, the first record's address, the record stride and the
// current and next record addresses.
struct KeyframeCursor {
    uint8_t unknown_0x00[4];
    int32_t count;       // +0x04
    uint32_t base;       // +0x08
    uint32_t stride;     // +0x0C
    uint32_t current;    // +0x10
    uint32_t next;       // +0x14
};
static_assert(offsetof(KeyframeCursor, count) == 4 && offsetof(KeyframeCursor, next) == 0x14, "0x0015F3D0");

// 0x0015F3D0 (fastcall ECX = cursor, EDX = index): when the (signed) index is below the count, current = base +
// index * stride and next = current + stride (32-bit arithmetic). Otherwise nothing.
void select_keyframe(KeyframeCursor* cursor, int32_t index);
// 0x0015F4A0 (stdcall RET 8: owner, index): select_keyframe on [owner + 0x44].
void select_keyframe_of(xmem::GuestAddr owner, int32_t index);
// 0x0015F3F0 (fastcall ECX = cursor, EDX = out, stack t; RET 4): out = current's four floats (t bits == 0), next's
// (t bits == 1.0f) or current + (next - current) * t; the records are 16-byte aligned (MOVAPS).
void blend_keyframes(const KeyframeCursor* cursor, float* out, float t);
// 0x0015F4C0 (stdcall RET 0xC: owner, out, t): blend_keyframes on [owner + 0x44].
void blend_keyframes_of(xmem::GuestAddr owner, float* out, float t);

// --- Object update calls (virtual dispatch) ---

// 0x0016B720 (stdcall RET 4): 0x800401F0 when [self + 0xC] is zero; otherwise calls slot 0x1C when [self + 0x38] is set
// (with self + 0x34), slot 0x28 and 0x2C for the pending words at +0x24C and +0x250 whose top bit is set (the word
// without it), and slot 0x5C for +0x254 when bit 0 of the byte +0x284 is set. Returns the last of those slots' results.
uint32_t run_pending_calls(xmem::GuestAddr self);
// 0x00169F50 (stdcall RET 4): 0x800401F0 when [self + 0xC] is zero; otherwise calls slot 0x20 of every non-null object
// in the pointer list [self + 0x14, self + 0x18). Returns the last call's result (0 when there is none).
uint32_t call_each_member(xmem::GuestAddr self);

// The calls above need the render device's address: the one stored at kDevicePointer.
inline xmem::GuestAddr render_device() {
    return *xmem::host<xmem::GuestAddr>(kDevicePointer);
}

}  // namespace game::render
