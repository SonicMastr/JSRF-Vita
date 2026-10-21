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

// The calls above need the render device's address: the one stored at kDevicePointer.
inline xmem::GuestAddr render_device() {
    return *xmem::host<xmem::GuestAddr>(kDevicePointer);
}

}  // namespace game::render
