#include "nv2a_vertex_cg.h"

#include <xshader/cg_vertex.h>

namespace rhi::gxm::m17 {
namespace {

// The window-to-clip conversion of libs/rhi/src/gles2/programs.cpp (the `tail` string), term for term; the Cg here is
// that GLSL with vec4 -> float4 and vec2 -> float2. nv_target is (width, height, depth scale) of the bound target and
// nv_texture_scale01 / 23 the UV scales of stages 0/1 and 2/3, all per-draw scalars in the default uniform buffer
// (M17-D6).
//
// Not the same as the GLES2 tail in one place: GL window rows run bottom-up, so that tail writes -clip_y. A GXM draw
// uses a viewport with a negative y scale so that D3D pixel row r is surface row r (spec M17, "Viewport and
// orientation"), which takes D3D's clip y unnegated. The M16 wrapper (gxm/vertex_bank.cpp) did the same.
//
// Exactness: the strict tail's nv_window_w holds the NV2A's signed-zero test, `1.0 / value`, evaluated on the actual
// value; a compiler that folds it with fast math could change the sign of a zero w, which is why the strict program is
// compiled with -nofastmath (M17-D9 "Compile"). The strict text is the production GLSL's, term for term, except that
// the NaN test is nv_isnan (xshader glsl_vertex.cpp kCgNanTest, which the program body declares): the SGX takes an
// infinite w for a NaN in `value != value`, and an infinite w must clamp, not pass through.
constexpr const char* kStrictTailDeclarations = R"(
uniform float4 nv_target;
uniform float4 nv_texture_scale01;
uniform float4 nv_texture_scale23;
float nv_window_w(float value) {
    if (nv_isnan(value)) return value;
    bool positive = value > 0.0 || (value == 0.0 && 1.0 / value > 0.0);
    return positive ? min(max(value, 5.42101086242752217e-20), 18446744073709551616.0)
                    : min(max(value, -18446744073709551616.0), -5.42101086242752217e-20);
}
)";

// The bounded lowering's tail (spec M17-D9 "Parallel mode"): the same function with no branch. psp2cgc turns the strict
// text's early return and its `positive ? min(max(...)) : min(max(...))` (a select whose arms are expressions) into
// three `br` instructions, which put the program in per-instance mode (tools/gxmbank verify refuses it). Every step
// here is a select between plain values or a min/max, which compile to predicated moves.
//
// The result equals the strict nv_window_w for every float, not only for the values a bounded program produces: w
// can be NaN or infinite when an RCP, RSQ, EXP, LOG or LIT result reaches it (the bounded lowering keeps those
// helpers), and the bounded program's NaN and infinity handling must not differ from the strict one's.
//   - probe is `value` except at a zero, where 1.0 / value is the signed infinity that tells -0 from +0 (the same
//     test as the strict text; the division is evaluated for every value, and for a non-zero value its result is not
//     used). value > 0 and value == 0 && 1 / value > 0 together are probe > 0.
//   - A positive w is clamped to [lo, hi] and a negative one to [-hi, -lo]. min(max(|v|, lo), hi) negated for a
//     negative w is min(max(v, -hi), -lo): lo < hi, so the clamp is odd-symmetric. An infinity clamps to the edge.
//   - A NaN fails probe > 0, takes the negative arm, and is replaced by the NaN itself in the last select. The test is
//     nv_isnan, an integer compare of the bits (glsl_vertex.cpp kCgNanTest): the SGX takes an infinity for a NaN in
//     every float comparison of a value with itself, and an infinite w must clamp, not pass through.
constexpr const char* kBoundedTailDeclarations = R"(
uniform float4 nv_target;
uniform float4 nv_texture_scale01;
uniform float4 nv_texture_scale23;
float nv_window_w(float value) {
    float probe = value == 0.0 ? 1.0 / value : value;
    float magnitude = min(max(abs(value), 5.42101086242752217e-20), 18446744073709551616.0);
    float window = probe > 0.0 ? magnitude : -magnitude;
    return nv_isnan(value) ? value : window;
}
)";

// The same tail for a bounded program whose bounds prove oPos.w is not a NaN (xshader VertexGpuSource::
// position_w_may_be_nan false, 17 of the 20 programs fast_route213 draws): the last select's condition can never hold, so
// it is left out (psp2shaderperf: cmp.eq, add.fx8, or.u32, cmp.eq.u8 and a predicated mov).
constexpr const char* kBoundedTailDeclarationsNotNaN = R"(
uniform float4 nv_target;
uniform float4 nv_texture_scale01;
uniform float4 nv_texture_scale23;
float nv_window_w(float value) {
    float probe = value == 0.0 ? 1.0 / value : value;
    float magnitude = min(max(abs(value), 5.42101086242752217e-20), 18446744073709551616.0);
    return probe > 0.0 ? magnitude : -magnitude;
}
)";

std::string main_signature(const xshader::VertexCg& body, bool points) {
    std::string text = "void main(";
    // ATTR<n> carries NV2A register vn, so the binding plan (vertex_binding_plan) addresses attributes by NV2A register.
    for (const uint8_t input : body.inputs) {
        const std::string number = std::to_string(input);
        text += "float4 nv_input_" + number + " : ATTR" + number + ", ";
    }
    text += "out float4 nv_position : POSITION, out float4 nv_diffuse : COLOR0, out float4 nv_specular : COLOR1,\n"
            "          out float4 nv_texcoord0 : TEXCOORD0, out float4 nv_texcoord1 : TEXCOORD1,\n"
            "          out float4 nv_texcoord2 : TEXCOORD2, out float4 nv_texcoord3 : TEXCOORD3";
    // PSIZE is required by the primitive type: libgxm's debug library refuses SCE_GXM_PRIMITIVE_POINTS from a vertex
    // program that does not output it (SDK Graphics guide, sceGxmDraw), and a non-point draw has no use for it.
    if (points) text += ",\n          out float nv_point_size : PSIZE";
    text += ") {\n";
    return text;
}

std::string main_body(const xshader::VertexCg& body, bool points) {
    std::string text = "    float4 result_pos, result_d0, result_d1, result_uv0, result_uv1, result_uv2, result_uv3;\n"
                       "    float result_fog;\n";
    if (points) text += "    float4 result_pts, result_b0, result_b1;\n";
    text += "    nv2a_vertex(result_pos, result_d0, result_d1, result_uv0, result_uv1, result_uv2, result_uv3, "
            "result_fog";
    if (points) text += ", result_pts, result_b0, result_b1";
    for (const uint8_t input : body.inputs) text += ", nv_input_" + std::to_string(input);
    text += ");\n";
    // GXM's viewport has z offset = z scale = 0.5, so clip z = 2 * depth - w turns back into D3D's depth [0, 1]
    // (SDK context.h, sceGxmSetViewport).
    text += R"(    float window_w = nv_window_w(result_pos.w);
    float2 snapped = sign(result_pos.xy) * floor(abs(result_pos.xy * 16.0)) / 16.0;
    float clip_x = (2.0 * snapped.x / nv_target.x - 1.0) * window_w;
    float clip_y = (1.0 - 2.0 * snapped.y / nv_target.y) * window_w;
    float clip_z = (result_pos.z / nv_target.z) * window_w;
    nv_position = float4(clip_x, clip_y, 2.0 * clip_z - window_w, window_w);
)";
    if (points) text += "    nv_point_size = max(1.0, result_pts.x);\n";
    text += R"(    nv_diffuse = result_d0; nv_specular = result_d1;
    nv_texcoord0 = result_uv0; nv_texcoord1 = result_uv1; nv_texcoord2 = result_uv2; nv_texcoord3 = result_uv3;
    nv_texcoord0.xy *= nv_texture_scale01.xy; nv_texcoord1.xy *= nv_texture_scale01.zw;
    nv_texcoord2.xy *= nv_texture_scale23.xy; nv_texcoord3.xy *= nv_texture_scale23.zw;
}
)";
    return text;
}

}  // namespace

std::string build_nv2a_vertex_cg(const VertexProgramSnapshot& snapshot, xshader::VertexArithmetic arithmetic,
                                 bool points, std::string& reason) {
    // One program per microcode, whatever the vertex declaration: every register the program reads is an argument
    // (declared_inputs defaults to all sixteen), the same set used_inputs() holds. The limits admit the whole
    // constant file, so the bindings are the snapshot's for both arithmetics.
    xshader::VertexCgLimits limits;
    limits.attributes = 16;
    limits.constants = 192;
    limits.relative_constants = true;
    limits.auxiliary_outputs = points;
    limits.arithmetic = arithmetic;
    xshader::VertexCg body;
    if (!xshader::build_cg_vertex(snapshot.program(), limits, body, reason)) return {};

    std::string source = std::move(body.source);
    // The native lowering (spec M27-D2) shares the bounded one's branch-free window tail.
    if (arithmetic == xshader::VertexArithmetic::Strict) source += kStrictTailDeclarations;
    else source += body.position_w_may_be_nan ? kBoundedTailDeclarations : kBoundedTailDeclarationsNotNaN;
    source += main_signature(body, points);
    source += main_body(body, points);
    return source;
}

std::string build_nv2a_vertex_cg(const VertexProgramSnapshot& snapshot, xshader::VertexArithmetic arithmetic,
                                 bool points) {
    std::string reason;
    return build_nv2a_vertex_cg(snapshot, arithmetic, points, reason);
}

}  // namespace rhi::gxm::m17
