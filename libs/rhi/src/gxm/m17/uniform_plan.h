#pragma once
// M17 native GXM renderer: the uniform block planner (spec M17-D6; plan Task 13). Portable code: no libgxm include.
//
// Per draw the renderer needs up to three blocks of uniform data in the frame slot, and the cheapest block is the one
// it does not write. This class decides, for each block kind, how many bytes to reserve (always rounded to 64, the slot
// alignment of M17-D5), whether the block written for an earlier draw of the frame can be bound again, and what bytes a
// new block holds. It owns no slot memory: the caller copies Block::data into the slot (when `reuse` is false) and
// binds the slot address, and the state shadow (state_shadow.h) decides whether sceGxmSet*UniformBuffer is needed.
//
//   NV2A vertex constants  The bytes are VertexDrawData::constants() in ascending slot order (a relative-addressed
//                          program: all 192 registers, 3,072 bytes, and for the bounded program a zero row before and
//                          after them, 3,104 bytes reserved as 3,136; otherwise 16 bytes a static binding, rounded up
//                          to 64). Reuse is decided without looking at a byte: the producer's constant generation
//                          (xd3d8 StateBlock::vs_constant_generation, bumped only when a write changed bytes) must be
//                          equal and non-zero, and the shader snapshot, the selected lowering and the layout must be
//                          the same. Generation 0 means "unknown" and never reuses. The PC census measured reuse at
//                          3-10% of NV2A draws, so the check is two integer compares and two pointer compares, never a
//                          byte compare of 3 KB.
//   fragment               A key-specialized block holding only the numeric fields the program reads, laid out by
//                          fragment_layout(), which the Cg emitter (plan Task 16) shares so that the shader's
//                          register_buffer declaration and the CPU writer cannot disagree. Reuse compares the new block
//                          against a host copy of the last block written (never the uncached slot) with 32-bit word
//                          loads (Vita newlib's memcmp is a byte loop), and needs the same layout.
//   fixed vertex           The 352-byte VertexUniforms, rounded to 384, with world_view_proj's z column doubled
//                          (fixed_vertex_cg.h: the program's clip z is then z - w), compared the same way.
//
// Blocks are never reused across frames, so slot retirement stays per frame (M17-D6): call restart_reuse() at the start
// of every frame, and also when a frame continues into another slot, because a block written to one slot cannot be
// bound from the next.
//
// The default uniform buffers (the per-draw scalars) have their own rule, default_needs_reserve().
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <rhi/vertex_payload.h>

#include "program_keys.h"

namespace rhi::gxm::m17 {

// A planned block. `bytes` is the reservation (the payload rounded up to `align`), the quantity the slot ring is asked
// for and the census sized (frame_census.cpp). `data` and `data_bytes` are the payload to copy when `reuse` is false:
//   - NV2A: the draw's own constants (valid while the VertexDrawData lives);
//   - fragment and fixed: the planner's host copy of the block it just made (valid until the next call of the same
//     kind, and until the planner is destroyed).
// The block the program reads is `zero_before` zero bytes, the payload, then `zero_after` zero bytes (copy_block writes
// all three); only the padded NV2A block has zero rows. The bytes after them, up to `bytes`, are padding.
// A kind with nothing to upload (a program with no static bindings, a fragment program that reads no uniform) returns
// bytes == 0, reuse == false and no data: the caller reserves and binds nothing.
struct Block {
    bool reuse = false;
    size_t bytes = 0;
    size_t align = 64;
    const uint8_t* data = nullptr;
    size_t data_bytes = 0;
    size_t zero_before = 0;
    size_t zero_after = 0;
};

// Writes the block a program reads into `destination`, which has room for `block.bytes`: the leading zero bytes, the
// payload and the trailing zero bytes.
void copy_block(const Block& block, uint8_t* destination);

// ---- the fragment block's layout ----

// The numeric inputs of a fragment program (spec M17-D6: "its c0/c1 entries, final c0/c1, bump, alpha reference, and the
// LOD bias of each stage that M17-D8 rule 3 reads in the shader"). The fog colour is the one addition: the combiner
// source reads it through register 3 (gles2/combiner_source.cpp, read_register), so a program that does read it needs it.
enum class FieldId : uint8_t {
    StageC0,     // index: the register the source names: the stage when kCombinerUniqueC0 is set, else 0.   float4
    StageC1,     // likewise for kCombinerUniqueC1.                                                          float4
    FinalC0,     //                                                                                          float4
    FinalC1,     //                                                                                          float4
    FogColor,    //                                                                                          float4
    Bump,        // index: the stage (1-3) whose BUMPENVMAP offset reads it; (00, 01, 10, 11) in x, y, z, w  float4
    AlphaThreshold,   // the exact float threshold(s) of the alpha test (alpha_byte_threshold): a float, or for Equal
                      // and NotEqual a float2 (low, high); gles2::native_cg_alpha_test says what the program does
                      // with it                                                                 float or float2
    LodBias,     // index: the stage; one float. The stages share one register: the field of stage n sits at
                 // register_offset + 4 * n, the lane the GLSL's `lod_bias.xyzw` has always used (lane = stage)  float
};

struct FieldRef {
    FieldId id = FieldId::StageC0;
    uint8_t index = 0;
    uint16_t offset = 0;   // bytes from the start of the block; float4 fields start on a 16-byte boundary
    uint16_t size = 16;    // bytes written: 16, or 4 for LodBias

    friend bool operator==(const FieldRef& a, const FieldRef& b) {
        return a.id == b.id && a.index == b.index && a.offset == b.offset && a.size == b.size;
    }
    friend bool operator!=(const FieldRef& a, const FieldRef& b) { return !(a == b); }
};

// The fields `key`'s program reads, in a fixed order (c0 ascending, c1 ascending, final c0, final c1, fog colour, bump
// ascending, alpha threshold, LOD bias), each at the next free offset. A field the key does not read is absent. The
// family decides what can appear: a stage-family (non-combiner) program has only AlphaThreshold and LodBias.
//
// A LOD bias field exists for stage n exactly when the key samples stage n and reads[n].bias is ShaderBias, the only
// bias form that needs a uniform (sampler_words.h: Dropped has no bias, ControlWord has it in the texture's control
// word). The LodBias fields share one run of four floats after the alpha threshold: stage n's is the run's lane n.
std::vector<FieldRef> fragment_layout(const FragmentProgramKey& key);

// The alpha test's thresholds (spec M17-D1). The test is on the byte floor(f32(f32(alpha * 255) + 0.5)), the rounding
// the GLSL and the CPU reference use, which rises with alpha. alpha_byte_threshold(k) is the smallest float alpha whose
// byte is at least k, for k in 1..255, so for every float alpha `alpha >= alpha_byte_threshold(k)` is `byte >= k`. Below
// 1 it is -1 and above 255 it is 2, outside every alpha a program compares (the colour is clamped to [0, 1]), so the
// compare is true or false for all of them. Computed once, by bisection over the float bit patterns of [0, 1].
float alpha_byte_threshold(int k);
// The reference byte of an ALPHAREF that xd3d8 passes as byte / 255 (draw_state.cpp): floor(f32(ref * 255) + 0.5), the
// GLSL's rounding, which gives the byte back for all 256 of them.
int alpha_reference_byte(float alpha_ref);

// The payload size of a layout: the end of its last register, a multiple of 16. 0 for an empty layout.
size_t fragment_layout_bytes(const std::vector<FieldRef>& layout);

// The Cg name of a field, as the source declares it: stage_c0_<n>, stage_c1_<n>, final_c0, final_c1, fog_color,
// bump_<n>, alpha_threshold, lod_bias_<n>.
std::string field_name(const FieldRef& field);

// ---- the default uniform buffers ----

// The program a default buffer was reserved under: any value that identifies the bound program of that stage. The
// renderer passes BoundState's vertex_program / fragment_program ids.
using ProgramId = uint32_t;

// Which stage's default buffer. The two have separate reservations in libgxm (sceGxmReserveVertexDefaultUniformBuffer,
// sceGxmReserveFragmentDefaultUniformBuffer), so each has its own state here.
enum class DefaultStage : uint8_t { Vertex = 0, Fragment = 1 };

// The per-draw scalars written into a default buffer (the NV2A `nv_target` and the texture scales, M17-D6): compared
// as bit patterns, so a -0 or a NaN payload is a different value and nothing compares unequal to itself.
struct DefaultValues {
    static constexpr size_t kMaxWords = 16;
    std::array<uint32_t, kMaxWords> bits{};
    uint32_t count = 0;   // 0: the program has no default uniforms

    static DefaultValues from_floats(const float* values, size_t count);   // count is clamped to kMaxWords
    friend bool operator==(const DefaultValues& a, const DefaultValues& b);
    friend bool operator!=(const DefaultValues& a, const DefaultValues& b) { return !(a == b); }
};

// ---- statistics ----

// Blocks of one kind. Bytes are the reservations (Block::bytes), so `reused_bytes` is the slot space and the copying
// the reuse saved.
struct KindStats {
    uint64_t written = 0, reused = 0;
    uint64_t written_bytes = 0, reused_bytes = 0;
    uint64_t total() const { return written + reused; }
};

struct Stats {
    KindStats nv2a, fragment, fixed;
    uint64_t default_reserved = 0, default_skipped = 0;
    uint64_t blocks() const { return nv2a.total() + fragment.total() + fixed.total(); }
    uint64_t reused() const { return nv2a.reused + fragment.reused + fixed.reused; }
};

class UniformPlanner {
public:
    // The block of an NV2A draw's constants (see the file comment for the reuse rule). `bounded_program` says which
    // program the draw binds: the bounded lowering's (VertexDrawData::lowering() bounded, and the bank had it), or a
    // strict one, the strict fallback of a bounded key included (spec M17-D11). A bounded relative-addressed program
    // reads the padded buffer (xshader glsl_vertex.cpp padded_constants: nv_constants[194], a zero row, the 192
    // registers, a zero row); a strict one the 192 registers.
    Block nv2a_constants(const VertexDrawData& data, bool bounded_program);

    // The block of a combiner or stage draw, for the layout fragment_layout(key) names. Fills the fields from the draw:
    // the combiner uniforms, the alpha thresholds of `pixel_uniforms.alpha_ref` under the key's compare, and each
    // stage's sampler LOD bias.
    Block fragment_block(const FragmentProgramKey& key, const DrawCall& draw);

    // The fixed-function vertex uniforms, as the GXM program reads them: world_view_proj's z column (elements 2, 6,
    // 10 and 14) times 2, every other value as it is.
    Block fixed_block(const VertexUniforms& uniforms);

    // Whether the default uniform buffer of `stage` must be reserved and written again before this draw (spec M17-D6):
    // after sceGxmBeginScene (`scene_began`: the first draw of a scene says so), after the stage's program changed, and
    // otherwise only when `values` changed.
    //
    // Call it for every draw and every stage, including a program with no default uniforms (pass count == 0): the
    // planner has to see every program change to know that going A, B, A drops A's reservation (libgxm drops it when
    // another program is set). A count of 0 returns false, since there is nothing to reserve.
    bool default_needs_reserve(ProgramId program, const DefaultValues& values, bool scene_began,
                               DefaultStage stage = DefaultStage::Vertex);

    // Forgets every block written so far: a new frame, or a frame that moved to another slot. The default-buffer state
    // is separate (it follows scenes and programs, not frames).
    void restart_reuse();

    const Stats& stats() const { return stats_; }

private:
    struct Nv2aLast {
        bool valid = false;
        const void* shader = nullptr;     // &VertexDrawData::shader(): the snapshot object (one per program)
        const void* lowering = nullptr;   // &VertexDrawData::lowering(): strict or bounded, within that snapshot
        bool padded = false;              // the block holds the zero rows of a bounded relative-addressed program
        uint64_t generation = 0;
    };
    struct DefaultState {
        bool reserved = false;   // a reservation made under `program` is still live
        ProgramId program = 0;
        DefaultValues values;
    };

    Nv2aLast nv2a_last_;

    bool fragment_valid_ = false;
    std::vector<FieldRef> fragment_fields_;       // the layout of fragment_last_
    std::vector<uint8_t> fragment_last_;          // the host copy of the last fragment block (payload bytes)
    std::vector<uint8_t> fragment_scratch_;       // the block being made
    std::vector<FieldRef> fragment_scratch_fields_;

    bool fixed_valid_ = false;
    std::array<uint32_t, sizeof(VertexUniforms) / 4> fixed_last_{};
    std::array<uint32_t, sizeof(VertexUniforms) / 4> fixed_scratch_{};

    DefaultState defaults_[2];
    Stats stats_;
};

}  // namespace rhi::gxm::m17
