#pragma once
// M17 native GXM renderer: how a draw's vertex bytes reach a vertex program's attributes (spec M17-D9, D9a; plan Task 30).
// Portable code: it builds a description of the attribute bindings and calls no libgxm function. The Vita core
// (vita/program_cache_vita.cpp) turns a VertexInputs into the SceGxmVertexAttribute and SceGxmVertexStream arrays of
// sceGxmShaderPatcherCreateVertexProgram, and the desktop tests check the decisions.
//
// Two streams exist (M17-D9a):
//   stream 0  the draw's vertex bytes, stride = the layout's stride, copied into the frame slot;
//   stream 1  the constant block (stride 0: every vertex reads the same bytes, SDK graphics guide, SceGxmVertexStream).
// An input the draw's layout does not supply reads the constant block, so one patched program serves every layout that
// binds the same inputs the same way.
//
// An input is named by what the program calls it: an NV2A register is `nv_input_<n>` (nv2a_vertex_cg.cpp), a
// fixed-function slot `in_position` ... `in_point_size` (fixed_vertex_cg.cpp), and the synthetic present and clear
// programs have their own two (shaders/*.vert.cg). psp2cgc numbers the registers of the inputs it keeps in declaration
// order, not by ATTRn (fixed_vertex_cg.h), so the device looks each name up in the compiled program and takes the
// register from reflection; a name the compiler stripped is not bound.
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <rhi/rhi.h>
#include <rhi/vertex_payload.h>

#include "fixed_vertex_key.h"
#include "gxm/m17/present_plan.h"

namespace rhi::gxm::m17 {

// ---- the constant block (M17-D9a) ----
//
// Lives in the first block of the texture arena (Device::default_attributes), read by the GPU: vertex defaults and the
// 1x1 white texel. kConstantBlockBytes is what the owner of the arena must set aside there ("under 1 KiB", M17-D3).
constexpr uint32_t kConstantBlockBytes = 1024;
// A float4 of zeros: the input an NV2A register reads when the vertex declaration lacks it (VertexInput::stream 1).
constexpr uint32_t kZeroInputOffset = 0;
// Nine float4 records, one per AttribSlot, holding D3D's defaults for an absent fixed-function attribute (M17-D9a): position
// (0,0,0,1), normal 0, diffuse (1,1,1,1), specular 0, UV0-3 (0,0,0,1), point size 1. Slot s is at kFixedDefaultsOffset + 16 s.
constexpr uint32_t kFixedDefaultsOffset = 64;
// The white texel the unbound stages sample (M17-D7): four bytes 0xFF, 16-aligned as SCE_GXM_TEXTURE_ALIGNMENT asks.
constexpr uint32_t kWhiteTexelOffset = 256;

// Fills `block` (kConstantBlockBytes bytes) with the zeros, the fixed-function defaults and the white texel.
void write_constant_block(uint8_t* block);

// ---- inputs ----

// What kind of program the inputs feed; it decides the parameter names.
enum class InputKind : uint8_t { Nv2a, Fixed, Present, Clear };

enum class InputFormat : uint8_t { F32, U8N };

struct VertexInput {
    uint8_t id = 0;          // Nv2a: register n; Fixed: AttribSlot; Present and Clear: 0 position, 1 uv / colour
    uint8_t stream = 0;      // 0 the draw's vertex bytes, 1 the constant block
    InputFormat format = InputFormat::F32;
    uint8_t components = 4;  // 1-4. The program may reflect a narrower input as four components: the patcher pads
    uint16_t offset = 0;     // bytes from the start of the vertex (stream 0) or of the constant block (stream 1)

    friend bool operator==(const VertexInput& a, const VertexInput& b) {
        return a.id == b.id && a.stream == b.stream && a.format == b.format && a.components == b.components &&
               a.offset == b.offset;
    }
};

struct VertexInputs {
    InputKind kind = InputKind::Nv2a;
    uint16_t stride = 0;               // stream 0's stride
    std::vector<VertexInput> inputs;   // ascending id

    // The streams the patched program declares: 2 when some input reads the constant block, else 1.
    unsigned stream_count() const;
    // Canonical bytes: the cache key's part for the layout.
    std::vector<uint8_t> encode() const;

    friend bool operator==(const VertexInputs& a, const VertexInputs& b) {
        return a.kind == b.kind && a.stride == b.stride && a.inputs == b.inputs;
    }
    friend bool operator!=(const VertexInputs& a, const VertexInputs& b) { return !(a == b); }
};

// The inputs of an NV2A program: every register it reads (VertexProgramSnapshot::used_inputs(), ascending), taken from
// the draw's compact layout where it declares the register (attribute i is declared()[i], M16-D3) and from the zero
// float4 otherwise. False with `reason` when the layout disagrees with the program.
bool nv2a_vertex_inputs(const VertexProgramSnapshot& snapshot, const VertexLayout& layout, VertexInputs& out,
                        std::string& reason);

// The inputs of a fixed-function or pre-transformed program: exactly the slots fixed_vertex_attributes_read(key) names,
// in ascending slot order, from the draw's layout where it has the slot and from the defaults otherwise. False with
// `reason` for a malformed layout.
bool fixed_vertex_inputs(const FixedVertexKey& key, const VertexLayout& layout, VertexInputs& out, std::string& reason);

// The synthetic programs' layouts (shaders/present.vert.cg, clear.vert.cg), which the present (Task 27) and the clears
// (Task 29) write vertices in. Each layout is one struct, defined once: PresentVertex (present_plan.h, stride 32:
// position float4 at 0, the back buffer coordinate (u, v) float2 at 16, then padding because psp2cgc 3.5.0 reflects a
// float2 attribute as four components) and ClearVertex below. A stride is sizeof of its struct.
//   clear  stride 32: clip-space position float4 at 0, the colour float4 at 16
struct ClearVertex {
    float position[4];
    float colour[4];
};
static_assert(sizeof(ClearVertex) == 32, "the clear vertex program's stream stride");
constexpr uint32_t kClearVertexStride = sizeof(ClearVertex);
VertexInputs present_vertex_inputs();
VertexInputs clear_vertex_inputs();

// The name of the program parameter an input feeds.
std::string input_parameter_name(InputKind kind, uint8_t id);

// Spec M17-D1, as GLES2 does (gles2_backend.cpp execute): a PointSize attribute must be Float1, on a PointList, with
// finite non-negative values (-0 allowed). Checked before any resource changes, so a refused frame leaves them as they
// were. NV2A draws have no PointSize attribute. False with `err` set for the first violation.
bool check_point_sizes(const FrameList& frame, std::string& err);

}  // namespace rhi::gxm::m17
