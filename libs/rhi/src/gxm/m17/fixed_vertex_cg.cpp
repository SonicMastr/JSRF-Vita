#include "fixed_vertex_cg.h"

#include <string>

namespace rhi::gxm::m17 {

namespace {

// ---- the VertexUniforms layout ----
//
// The Cg declares the fields in this order, and the register buffer packs them in declaration order with no gaps
// (a float4 starts on a 64-bit boundary, which every row does), so a field's offset is the sum of the rows before
// it. The assertions below tie each offset to the C++ struct that the CPU fills, so a reordered or inserted field
// stops the build instead of corrupting a frame.
constexpr size_t kRowBytes = 16;
constexpr size_t kTexMatrixBytes = sizeof(VertexUniforms::tex_matrix[0]);

static_assert(offsetof(VertexUniforms, world_view_proj) == 0 * kRowBytes, "world_view_proj: rows 0-3");
static_assert(offsetof(VertexUniforms, world_view) == 4 * kRowBytes, "world_view: rows 4-7");
static_assert(offsetof(VertexUniforms, tex_matrix) == 8 * kRowBytes, "tex_matrix0: rows 8-11");
static_assert(offsetof(VertexUniforms, tex_matrix) + kTexMatrixBytes == 12 * kRowBytes, "tex_matrix1: rows 12-15");
static_assert(offsetof(VertexUniforms, light_direction) == 16 * kRowBytes, "light_direction: row 16");
static_assert(offsetof(VertexUniforms, light_diffuse) == 17 * kRowBytes, "light_diffuse: row 17");
static_assert(offsetof(VertexUniforms, light_ambient) == 18 * kRowBytes, "light_ambient: row 18");
static_assert(offsetof(VertexUniforms, material_diffuse) == 19 * kRowBytes, "material_diffuse: row 19");
static_assert(offsetof(VertexUniforms, material_emissive) == 20 * kRowBytes, "material_emissive: row 20");
static_assert(offsetof(VertexUniforms, ambient) == 21 * kRowBytes, "ambient: row 21");
static_assert(offsetof(VertexUniforms, ambient) + sizeof(VertexUniforms::ambient) == sizeof(VertexUniforms),
              "the struct ends with the ambient row: no field is missing from the table");

// The indices of vertex_uniform_fields(), for the prefix rules below.
enum Field : size_t {
    kWorldViewProj,
    kWorldView,
    kTexMatrix0,
    kTexMatrix1,
    kLightDirection,
    kLightDiffuse,
    kLightAmbient,
    kMaterialDiffuse,
    kMaterialEmissive,
    kAmbient,
    kFieldCount
};
static_assert(kFieldCount == kVertexUniformFieldCount, "one enumerator per row of the table");

// ---- what a key reads ----

bool is_fixed_function(const FixedVertexKey& key) { return key.mode == VertexMode::FixedFunction; }

// A pre-transformed vertex is never lit and has no matrices (the GLSL's `lit` and its stage branch test the mode).
bool is_lit(const FixedVertexKey& key) { return is_fixed_function(key) && key.lighting; }

bool uses_matrix(const FixedVertexKey& key, int stage) { return is_fixed_function(key) && key.tex_matrix[stage]; }

bool uses_normal_texgen(const FixedVertexKey& key, int stage) {
    return is_fixed_function(key) && key.tex_source[stage] == TexSource::CameraSpaceNormal;
}

// The camera-space normal (n, 0) * world_view: lighting and camera-space-normal texgen read it.
bool needs_camera_normal(const FixedVertexKey& key) {
    return is_lit(key) || uses_normal_texgen(key, 0) || uses_normal_texgen(key, 1);
}

// Which UV set stage `stage` reads: 0 or 1, or -1 for camera-space-normal texgen, which reads the normal instead. A
// pre-transformed stage reads UV1 when its key says UV1 and UV0 for any other source (plan ruling R8).
int stage_uv_set(const FixedVertexKey& key, int stage) {
    const TexSource source = key.tex_source[stage];
    if (is_fixed_function(key) && source == TexSource::CameraSpaceNormal) return -1;
    return source == TexSource::UV1 ? 1 : 0;
}

// The point size is written only by a point program, and read only if the layout has the attribute.
bool reads_point_size(const FixedVertexKey& key) { return key.points && key.point_size_input; }

// The outputs a stage fragment program reads (FixedVertexKey::stage_fragment): COLOR0 and TEXCOORD0/1.xy. Every value
// written is the one the full program writes, computed the same way; the outputs no stage program reads are not
// written at all, which leaves out their moves (a float4 output is two 64-bit writes) and their attribute fetches.
bool stage_outputs(const FixedVertexKey& key) { return key.stage_fragment; }

// How many of the VertexUniforms fields (a prefix of the table) the program declares. A pre-transformed program has no
// vertex uniforms. A fixed-function one always reads WORLD*VIEW*PROJECTION, and then the last field it needs in
// struct order decides the rest: fields before a used field are padding that keeps the used field at its offset.
size_t declared_field_count(const FixedVertexKey& key) {
    if (!is_fixed_function(key)) return 0;
    if (is_lit(key)) return kFieldCount;   // the light, material and ambient rows come last in the struct
    if (uses_matrix(key, 1)) return kTexMatrix1 + 1;
    if (uses_matrix(key, 0)) return kTexMatrix0 + 1;
    if (needs_camera_normal(key)) return kWorldView + 1;
    return kWorldViewProj + 1;
}

// ---- the text ----

const char* source_name(TexSource source) {
    switch (source) {
    case TexSource::UV0: return "UV0";
    case TexSource::UV1: return "UV1";
    case TexSource::CameraSpaceNormal: return "camera-space normal";
    }
    return "UV0";
}

std::string uniform_declarations(size_t count) {
    std::string text = "#pragma register_buffer BUFFER[0]\n";
    const auto& fields = vertex_uniform_fields();
    for (size_t i = 0; i < count; ++i) {
        text += "uniform float4 ";
        text += fields[i].name;
        if (fields[i].rows > 1) text += "[" + std::to_string(fields[i].rows) + "]";
        text += " : BUFFER[0];\n";
    }
    return text;
}

// "name[0], name[1], name[2], name[3]": a matrix's four rows, the arguments of transform_rows.
std::string rows_of(const std::string& matrix) {
    return matrix + "[0], " + matrix + "[1], " + matrix + "[2], " + matrix + "[3]";
}

// `value` times the D3D matrix `matrix` (four float4 rows), as the key computes it. The bank's program sums
// value.x * row0 + value.y * row1 + value.z * row2 + value.w * row3 (transform_rows; psp2cgc -O3 with fast math orders
// it as it likes). The GLES2-arithmetic twin (FixedVertexKey::gles2_arithmetic) writes it as vitaGL's translation of
// fixed.vert.glsl's `m * v` does, Cg's mul(v, M) with M built from the rows (vglMul), which the bank compiles at
// vitaGL's -O1 like the GLES2 program: ((x r0 + y r1) + z r2) + w r3, each product and sum rounded.
std::string transform(const FixedVertexKey& key, const std::string& value, const std::string& matrix) {
    if (key.gles2_arithmetic) return "mul(" + value + ", float4x4(" + rows_of(matrix) + "))";
    return "transform_rows(" + value + ", " + rows_of(matrix) + ")";
}

std::string colour_expression(const char* attribute, bool d3dcolor) {
    // A D3DCOLOR is stored as bytes B, G, R, A; read as normalised unsigned bytes it arrives as (x = B, y = G,
    // z = R, w = A), so .zyxw puts it in R, G, B, A (fixed.vert.glsl, vertex_color).
    return std::string(attribute) + (d3dcolor ? ".zyxw" : "");
}

// Stage `stage`'s coordinates for a fixed-function vertex (fixed.vert.glsl, stage_coordinates). Camera-space-normal
// texgen gives (nx, ny, nz, 1). A UV set with a texture matrix is (u, v, 1, 0) first, as D3D does for 2D coordinates.
// A matrix applies to either source.
std::string fixed_function_stage(const FixedVertexKey& key, int stage) {
    const std::string number = std::to_string(stage);
    std::string text = "    {   // stage " + number + ": " + source_name(key.tex_source[stage]) +
                       (key.tex_matrix[stage] ? ", times its texture matrix" : "") + "\n";
    if (key.tex_source[stage] == TexSource::CameraSpaceNormal) {
        text += "        float4 coordinates = float4(camera_normal, 1.0);\n";
    } else {
        text += "        float4 uv = in_uv" + std::to_string(stage_uv_set(key, stage)) + ";\n";
        text += key.tex_matrix[stage] ? "        float4 coordinates = float4(uv.xy, 1.0, 0.0);\n"
                                      : "        float4 coordinates = uv;\n";
    }
    if (key.tex_matrix[stage]) text += "        coordinates = " + transform(key, "coordinates", "tex_matrix" + number) + ";\n";
    text += "        out_uv" + number + (stage_outputs(key) ? " = coordinates.xy;\n    }\n" : " = coordinates;\n    }\n");
    return text;
}

// D3D's lit diffuse colour for one directional light (spec M3b section 4.4, facts section 8; fixed.vert.glsl,
// lit_diffuse): saturate(Emissive + AMBIENT*Ma + La*Ma + max(0, N . -L) * Ld * Md), alpha = Md.a. The terms are in the
// GLSL's order and grouping: ((emissive + ambient) + light_ambient) + ((n_dot_l * light_diffuse) * material_diffuse).
const char* const kLitDiffuse =
    "    float n_dot_l = max(0.0, dot(camera_normal, -light_direction.xyz));\n"
    "    out_diffuse = float4(saturate(material_emissive.rgb + ambient.rgb + light_ambient.rgb +\n"
    "                                  n_dot_l * light_diffuse.rgb * material_diffuse.rgb),\n"
    "                         saturate(material_diffuse.a));\n";
const char* const kLitSpecular =
    "    // SPECULARENABLE is 0 on every lit draw (M3b facts section 8).\n"
    "    out_specular = float4(0.0, 0.0, 0.0, 0.0);\n";

}  // namespace

const std::array<VertexUniformField, kVertexUniformFieldCount>& vertex_uniform_fields() {
    static const std::array<VertexUniformField, kVertexUniformFieldCount> fields = {{
        {"world_view_proj", offsetof(VertexUniforms, world_view_proj), 4},
        {"world_view", offsetof(VertexUniforms, world_view), 4},
        {"tex_matrix0", offsetof(VertexUniforms, tex_matrix), 4},
        {"tex_matrix1", offsetof(VertexUniforms, tex_matrix) + kTexMatrixBytes, 4},
        {"light_direction", offsetof(VertexUniforms, light_direction), 1},
        {"light_diffuse", offsetof(VertexUniforms, light_diffuse), 1},
        {"light_ambient", offsetof(VertexUniforms, light_ambient), 1},
        {"material_diffuse", offsetof(VertexUniforms, material_diffuse), 1},
        {"material_emissive", offsetof(VertexUniforms, material_emissive), 1},
        {"ambient", offsetof(VertexUniforms, ambient), 1},
    }};
    return fields;
}

uint32_t fixed_vertex_attributes_read(const FixedVertexKey& key) {
    if (key.mode == VertexMode::Nv2a) return 0;
    auto bit = [](AttribSlot slot) { return uint32_t(1) << unsigned(slot); };
    uint32_t mask = bit(AttribSlot::Position);
    // UV2, UV3 and the specular colour pass through to outputs a stage fragment program does not read.
    if (!stage_outputs(key)) mask |= bit(AttribSlot::Tex2) | bit(AttribSlot::Tex3);
    if (needs_camera_normal(key)) mask |= bit(AttribSlot::Normal);
    if (!is_lit(key)) mask |= bit(AttribSlot::Diffuse);
    if (!is_lit(key) && !stage_outputs(key)) mask |= bit(AttribSlot::Specular);
    for (int stage = 0; stage < 2; ++stage) {
        const int set = stage_uv_set(key, stage);
        if (set == 0) mask |= bit(AttribSlot::Tex0);
        if (set == 1) mask |= bit(AttribSlot::Tex1);
    }
    if (reads_point_size(key)) mask |= bit(AttribSlot::PointSize);
    return mask;
}

std::string build_fixed_vertex_cg(const FixedVertexKey& key) {
    if (key.mode == VertexMode::Nv2a) return std::string();
    const bool fixed = is_fixed_function(key);

    std::string text;
    text += "// M17-D9a: the ";
    text += fixed ? "fixed-function" : "pre-transformed";
    text += " vertex program, the Cg twin of libs/rhi/src/gles2/shaders/fixed.vert.glsl (generated by\n"
            "// rhi::gxm::m17::build_fixed_vertex_cg; do not edit). Every key field is a compile-time branch.\n";

    if (fixed) {
        text += "\n// rhi::VertexUniforms, one float4 row at a time, at the C++ struct's offsets (M17-D6). The matrices are\n"
                "// D3D's: row-major, multiplying row vectors, so v * M is the sum of v's components times M's rows.\n";
        text += uniform_declarations(declared_field_count(key));
        if (!key.gles2_arithmetic)
            text += "\nfloat4 transform_rows(float4 value, float4 row0, float4 row1, float4 row2, float4 row3) {\n"
                    "    return value.x * row0 + value.y * row1 + value.z * row2 + value.w * row3;\n"
                    "}\n";
    }

    // One attribute per rhi::AttribSlot (ATTR0-ATTR7, and the point size as ATTR8 when it is read). An attribute the
    // layout lacks is fed from the constant default stream (M17-D9a).
    text += "\nvoid main(float4 in_position : ATTR0, float4 in_normal : ATTR1, float4 in_diffuse : ATTR2,\n"
            "          float4 in_specular : ATTR3, float4 in_uv0 : ATTR4, float4 in_uv1 : ATTR5,\n"
            "          float4 in_uv2 : ATTR6, float4 in_uv3 : ATTR7,\n";
    if (reads_point_size(key)) text += "          float in_point_size : ATTR8,\n";
    if (stage_outputs(key))
        text += "          out float4 out_clip : POSITION, out float4 out_diffuse : COLOR0,\n"
                "          out float2 out_uv0 : TEXCOORD0, out float2 out_uv1 : TEXCOORD1";
    else
        text += "          out float4 out_clip : POSITION, out float4 out_diffuse : COLOR0,\n"
                "          out float4 out_specular : COLOR1,\n"
                "          out float4 out_uv0 : TEXCOORD0, out float4 out_uv1 : TEXCOORD1,\n"
                "          out float4 out_uv2 : TEXCOORD2, out float4 out_uv3 : TEXCOORD3";
    if (key.points) text += ",\n          out float out_point_size : PSIZE";
    text += ") {\n";

    if (fixed) {
        // The position is (xyz, 1) whatever the attribute's w (D3D transforms an XYZ position; a Float4 position's w
        // is ignored).
        text += "    float4 d3d_position = " + transform(key, "float4(in_position.xyz, 1.0)", "world_view_proj") + ";\n";
        if (needs_camera_normal(key))
            text += "    float3 camera_normal = " + transform(key, "float4(in_normal.xyz, 0.0)", "world_view") + ".xyz;\n";
    } else {
        // XYZRHW vertices and the interpreter's output are already in clip space (plan rulings R5, R7).
        text += "    float4 d3d_position = in_position;\n";
    }

    if (is_lit(key)) {
        text += kLitDiffuse;
        if (!stage_outputs(key)) text += kLitSpecular;
    } else {
        text += "    out_diffuse = " + colour_expression("in_diffuse", key.diffuse_d3dcolor) + ";\n";
        if (!stage_outputs(key))
            text += "    out_specular = " + colour_expression("in_specular", key.specular_d3dcolor) + ";\n";
    }

    if (fixed) {
        text += fixed_function_stage(key, 0);
        text += fixed_function_stage(key, 1);
    } else {
        // A pre-transformed stage reads the UV set its key names (plan ruling R8): UV1 for UV1, UV0 otherwise.
        const char* const lanes = stage_outputs(key) ? ".xy" : "";
        text += "    out_uv0 = in_uv" + std::to_string(stage_uv_set(key, 0)) + lanes + ";\n";
        text += "    out_uv1 = in_uv" + std::to_string(stage_uv_set(key, 1)) + lanes + ";\n";
    }
    if (!stage_outputs(key))
        text += "    out_uv2 = in_uv2;   // stages 2 and 3 always use their own set (spec M5-D5)\n"
                "    out_uv3 = in_uv3;\n";

    // D3D's clip space to GXM's: depth goes from [0, w] to [-w, w] once; y keeps its sign because the viewport's y
    // scale is negative (spec M17-D4), where the GLSL negates y for GL's bottom-up viewport. A fixed-function program's
    // z is already doubled: the CPU writes world_view_proj's z column times 2 (UniformPlanner::fixed_block), so the
    // last row is one four-lane multiply-add and the tail one subtraction (psp2shaderperf: one cycle less). Scaling by
    // 2 commutes with every rounding of the row's products and sums, so z' - w is the round(2z - w) the mad gave
    // (barring a z term below 2^-125 or above 2^126, where flushing or overflow differs).
    if (fixed)
        text += "    out_clip = float4(d3d_position.x, d3d_position.y, d3d_position.z - d3d_position.w, d3d_position.w);\n";
    else
        text += "    out_clip = float4(d3d_position.x, d3d_position.y, 2.0 * d3d_position.z - d3d_position.w, "
                "d3d_position.w);\n";
    if (key.points)
        text += reads_point_size(key) ? "    out_point_size = max(1.0, in_point_size);\n"
                                      : "    out_point_size = 1.0;\n";
    text += "}\n";
    return text;
}

}  // namespace rhi::gxm::m17
