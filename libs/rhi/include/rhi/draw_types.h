#pragma once
// rhi's M3b value types (spec M3b §4.2): textures, pipeline state, samplers, vertex layouts, the program key, the
// uniform blocks and the self-describing draw record (plan ruling R1). rhi.h includes this header; recorders include
// rhi.h.
#include <cstddef>
#include <cstdint>
#include <memory>

namespace rhi {
class VertexDrawData;

// A texture's id. The recorder allocates ids; they are never reused and stay valid across frames. 0 = no texture.
using TextureId = uint32_t;

// Bytes in a FrameList's arena (FrameList::append), or in resident memory. size 0 = none.
// Spec M18-D4.11: a resident range names `size` bytes at `resident` in the memory the host registered
// (set_resident_memory, the guest block): a vertex buffer the game is not writing, read where it lies until the
// frame's recording is recycled, as the Xbox's GPU read it. `offset` is then unused. Read a range through
// FrameList::bytes, never as arena().data() + offset.
struct ArenaRange {
    uint32_t offset = 0;
    uint32_t size = 0;
    const uint8_t* resident = nullptr;
};

// A resident range of `size` bytes at `bytes` (spec M18-D4.11).
inline ArenaRange resident_range(const void* bytes, uint32_t size) {
    ArenaRange r;
    r.size = size;
    r.resident = static_cast<const uint8_t*>(bytes);
    return r;
}

// `size` bytes of `range` from its byte `start`, of the same kind (arena or resident).
inline ArenaRange subrange(ArenaRange range, uint32_t start, uint32_t size) {
    ArenaRange r = range;
    r.size = size;
    if (r.resident) r.resident += start;
    else r.offset += start;
    return r;
}

// The memory resident ranges may name: one block, registered once by the host before the first frame (the guest
// block, spec M18-D4.11), or none (nullptr, 0). validate and the backends accept a resident range only inside it.
void set_resident_memory(const void* base, size_t size);
// Whether [bytes, bytes + size) lies inside the registered resident memory.
bool in_resident_memory(const void* bytes, size_t size);
// Resident memory's write epoch (spec M18-D4.11): the recorder calls note_resident_write before it lets the game write
// a buffer that resident ranges named, so a renderer that keeps what it learnt from resident bytes (the gxm renderer's
// bounds scans) starts again when resident_epoch() moves.
void note_resident_write();
uint64_t resident_epoch();

// 2D texture formats (spec M3b §4.3, Textures). RGBA8 texels are R, G, B, A bytes. BC1 and BC2 are the DXT1 and DXT2/3
// blocks the Xbox stores (survey §6), uploaded unchanged. D24S8 is a depth target's format (spec M8-D3): the backend's
// depth-stencil format, never uploaded or sampled.
enum class TextureFormat : uint8_t { RGBA8, BC1, BC2, D24S8 };
// What a texture is for (spec M8-D3). A sampled texture is uploaded and sampled. A color target is drawn into by a
// pass and sampled by later passes; a depth target is a pass's depth buffer. Targets are never uploaded to.
enum class TextureUsage : uint8_t { Sampled, ColorTarget, DepthTarget };
struct TextureDesc {
    TextureFormat format = TextureFormat::RGBA8;
    uint32_t width = 0, height = 0, mip_levels = 1;
    TextureUsage usage = TextureUsage::Sampled;
};
// The bytes of mip level `mip`, tightly packed. Each level halves the width and height, down to 1. RGBA8 has 4 bytes a
// texel; BC1 has 8 and BC2 16 bytes per 4x4 block, and a partial block counts as a whole one.
uint32_t texture_level_size(const TextureDesc& desc, uint32_t mip);

enum class Prim : uint8_t { TriangleList, TriangleStrip, LineList, LineStrip, PointList };
enum class CompareFunc : uint8_t { Never, Less, Equal, LessEqual, Greater, NotEqual, GreaterEqual, Always };
enum class BlendFactor : uint8_t { Zero, One, SrcColor, OneMinusSrcColor, SrcAlpha, OneMinusSrcAlpha, DstAlpha,
                                   OneMinusDstAlpha, DstColor, OneMinusDstColor, SrcAlphaSaturate };
enum class BlendOp : uint8_t { Add, Subtract, ReverseSubtract, Min, Max };
enum class StencilOp : uint8_t { Keep, Zero, Replace, IncrementClamp, DecrementClamp, Invert, IncrementWrap,
                                 DecrementWrap };
enum class CullMode : uint8_t { None, Front, Back };
enum class FrontFace : uint8_t { CounterClockwise, Clockwise };

struct StencilState {
    bool enable = false;
    CompareFunc func = CompareFunc::Always;
    uint8_t ref = 0, read_mask = 0xFF, write_mask = 0xFF;
    StencilOp fail = StencilOp::Keep, depth_fail = StencilOp::Keep, pass = StencilOp::Keep;
};

// The fixed-function state a draw runs with (spec M3b §4.2). Blending uses the same factors and op for colour and alpha.
struct PipelineState {
    bool blend_enable = false;
    BlendFactor src = BlendFactor::One, dst = BlendFactor::Zero;
    BlendOp blend_op = BlendOp::Add;
    uint8_t color_write_mask = 0xF;            // bit 0 R, 1 G, 2 B, 3 A
    bool depth_enable = false;
    CompareFunc depth_func = CompareFunc::LessEqual;
    bool depth_write = true;
    StencilState stencil;
    CullMode cull = CullMode::None;
    FrontFace front_face = FrontFace::Clockwise;
};

enum class Filter : uint8_t { Point, Linear };
enum class AddressMode : uint8_t { Wrap, Mirror, Clamp };
struct Sampler {
    Filter min = Filter::Linear, mag = Filter::Linear, mip = Filter::Linear;
    bool mipmaps = true;                        // false: sample level 0 only (D3DTEXF_NONE mip filter)
    AddressMode u = AddressMode::Wrap, v = AddressMode::Wrap;
    float lod_bias = 0.0f;
};
struct TextureBinding {
    TextureId texture = 0;
    Sampler sampler;
};

// Vertex attributes. A slot's value is its shader input location (libs/rhi/src/sdlgpu/shaders/fixed.vs.hlsl).
// UByte4Norm is a D3DCOLOR: bytes B, G, R, A in memory; the fixed vertex program reorders it to R, G, B, A.
// PointSize is an optional raw float in backend point entries. The original
// eight fixed shader locations retain their values; point entries reflect it.
enum class AttribSlot : uint8_t { Position, Normal, Diffuse, Specular, Tex0, Tex1, Tex2, Tex3, PointSize };
enum class AttribType : uint8_t { Float1, Float2, Float3, Float4, UByte4Norm };
struct VertexAttribute {
    AttribSlot slot = AttribSlot::Position;
    AttribType type = AttribType::Float3;
    uint16_t offset = 0;                        // bytes from the start of the vertex
};
struct VertexLayout {
    uint16_t stride = 0;
    uint8_t count = 0;                          // attributes[0..count) are used
    VertexAttribute attributes[8];
};

// The fixed program family (spec M3b §4.4). Its fields reach the GPU programs as integer uniforms
// (libs/rhi/src/program_uniforms.h).
enum class VertexMode : uint8_t { FixedFunction, PreTransformed, Nv2a };
enum class TexSource : uint8_t { UV0, UV1, CameraSpaceNormal };
enum class StageOp : uint8_t { Disable, Modulate, SelectArg1, SelectArg2, BlendTextureAlpha };
enum class StageArg : uint8_t { Texture, Current, Diffuse };
struct StageKey {
    StageOp color_op = StageOp::Disable;
    StageArg color_arg1 = StageArg::Texture, color_arg2 = StageArg::Current;
    StageOp alpha_op = StageOp::Disable;
    StageArg alpha_arg1 = StageArg::Texture, alpha_arg2 = StageArg::Current;
};
struct ProgramKey {
    VertexMode vertex = VertexMode::PreTransformed;
    bool lighting = false;                      // FixedFunction only: one directional light
    TexSource tex_source[2] = {TexSource::UV0, TexSource::UV0};
    bool tex_matrix[2] = {false, false};        // multiply stage n's coordinates by VertexUniforms::tex_matrix[n]
    StageKey stages[2];                         // stage 0 then stage 1; Disable ends the chain
    CompareFunc alpha_test = CompareFunc::Always;   // Always = alpha test off
    // Spec M5-D1: run the register combiners of DrawCall::combiner instead of `stages`. combiner_textures has bit n set
    // when stage n samples its texture (its texture mode is PROJECT2D, PROJECT3D or BUMPENVMAP), so the draw must
    // bind textures[n].
    bool combiners = false;
    uint8_t combiner_textures = 0;
};

// Whether pixel stage `stage` (0 or 1) runs: its colour op is not Disable, and neither is any earlier stage's
// (Disable ends the chain; spec M3b §4.3).
bool program_stage_active(const ProgramKey& key, int stage);
// Whether the program samples texture `stage` (0-3): for combiners, its bit in combiner_textures; otherwise the stage
// runs and one of its ops reads the stage's texture (an argument is Texture, or the op is BlendTextureAlpha).
bool program_reads_texture(const ProgramKey& key, int stage);

// Equality for the backend caches' keys. VertexLayout compares stride, count and the first `count` attributes.
bool operator==(const StencilState& a, const StencilState& b);
bool operator==(const PipelineState& a, const PipelineState& b);
bool operator==(const Sampler& a, const Sampler& b);
bool operator==(const VertexAttribute& a, const VertexAttribute& b);
bool operator==(const VertexLayout& a, const VertexLayout& b);
bool operator==(const StageKey& a, const StageKey& b);
bool operator==(const ProgramKey& a, const ProgramKey& b);

// The fixed vertex program's uniforms (FixedFunction draws; spec M3b §4.4). Matrices are D3D's: row-major, multiplying
// row vectors (v * M). HLSL mirror: cbuffer VertexUniforms in libs/rhi/src/sdlgpu/shaders/fixed.vs.hlsl.
struct VertexUniforms {
    float world_view_proj[16];   // WORLD·VIEW·PROJECTION: object space to clip space
    float world_view[16];        // the normal matrix: camera-space normal = (n, 0) * world_view. xd3d8 supplies
                                 // WORLD·VIEW itself; D3D uses its inverse transpose, which is the same for rotations
                                 // and uniform scales (spec M3b §4.4: approximate shading)
    float tex_matrix[2][16];     // stage n's texture matrix, used when ProgramKey::tex_matrix[n]
    float light_direction[4];    // light 0's direction in camera space, normalised, pointing away from the light
    float light_diffuse[4];      // light 0's Diffuse
    float light_ambient[4];      // light 0's Ambient x the material's Ambient
    float material_diffuse[4];   // the material's Diffuse; its alpha is the lit alpha
    float material_emissive[4];  // the material's Emissive
    float ambient[4];            // the AMBIENT render state x the material's Ambient
};
static_assert(sizeof(VertexUniforms) == 352, "22 float4 registers, the size of the HLSL cbuffer");

// The fixed pixel program's uniforms. HLSL mirror: cbuffer PixelUniforms in fixed.ps.hlsl.
struct PixelUniforms {
    float alpha_ref = 0.0f;      // ALPHAREF / 255
    float pad[3] = {0, 0, 0};
};
static_assert(sizeof(PixelUniforms) == 16, "one float4 register");

// The register-combiner configuration of a draw (spec M5-D1, M5 §2.1), as the combiner pixel path reads it. The words
// are D3DPIXELSHADERDEF's; xshader::combiner::Config holds the same values for the CPU reference. HLSL mirror:
// cbuffer CombinerUniforms in fixed.ps.hlsl, where each group of four words is one uint4.
struct CombinerUniforms {
    uint32_t rgb_inputs[8] = {};
    uint32_t rgb_outputs[8] = {};
    uint32_t alpha_inputs[8] = {};
    uint32_t alpha_outputs[8] = {};
    float c0[8][4] = {};             // per-stage constants, RGBA in [0, 1]
    float c1[8][4] = {};
    float final_c0[4] = {};
    float final_c1[4] = {};
    float fog_color[4] = {};
    float bump[4][4] = {};           // stage n's BUMPENVMAT00, 01, 10, 11 (xd3d8 reads slots 22, 23, 25, 24)
    uint32_t final_abcd = 0;
    uint32_t final_efg = 0;
    uint32_t stage_count = 0;
    uint32_t flags = 0;              // CombinerFlag bits 0-3; bits 16-23 hold PSInputTexture's stage 2 and 3 inputs
    uint32_t texture_modes[4] = {};  // per stage, the PS_TEXTUREMODES value
};
static_assert(sizeof(CombinerUniforms) == 33 * 16, "33 float4 registers, the size of the HLSL cbuffer");
enum CombinerFlag : uint32_t {
    kCombinerMuxMsb = 1, kCombinerUniqueC0 = 2, kCombinerUniqueC1 = 4, kCombinerSpecular = 8,
};

// Where a draw lands, in pixels of its pass's target (the 640x480 back buffer, or a target texture), and its depth
// range.
struct Viewport {
    float x = 0, y = 0, width = 640, height = 480, min_z = 0, max_z = 1;
};

// One draw with everything it needs (plan ruling R1): there are no stateful set-commands.
struct DrawCall {
    PipelineState pipeline;
    ProgramKey program;
    VertexLayout layout;
    Viewport viewport;
    TextureBinding textures[4];   // stage n's texture; 0 where the program does not read it
    CombinerUniforms combiner{};  // read when program.combiners (spec M5-D1)
    VertexUniforms vertex_uniforms{};
    PixelUniforms pixel_uniforms{};
    ArenaRange vertices;          // the draw's vertices, already rebased so index 0 is the first byte
    ArenaRange indices;           // uint16 indices; size 0 = non-indexed
    std::shared_ptr<const VertexDrawData> vertex_data; // Nv2a only; immutable, never a guest/caller pointer
    // NV2A outputs use texels for linear render-target textures (M8-D3).
    // Applied after shader execution, once; other draws keep unit scales.
    float vertex_texture_scale[4][2] = {{1,1},{1,1},{1,1},{1,1}};
    Prim prim = Prim::TriangleList;
    // Spec M18-D4.15: the producer read every vertex of `vertices` and found its diffuse alpha 1.0
    // (rhi::prove_diffuse_alpha, rhi/diffuse_alpha.h). Only ever set by that function; false proves nothing.
    // It sits in the padding after `prim`, so a DrawCall keeps its size.
    bool diffuse_alpha_one = false;
    uint32_t first = 0;           // first vertex (non-indexed) or first index (indexed)
    uint32_t count = 0;           // vertices or indices
};

}  // namespace rhi
