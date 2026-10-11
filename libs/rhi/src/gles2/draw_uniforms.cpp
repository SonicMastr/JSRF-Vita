#include "gles2/draw_uniforms.h"
#include "gles2/programs.h"
#include "gles2/program_inputs.h"

namespace rhi::gles2 {
namespace {
enum VectorSlot : size_t {
    LightDirection, LightDiffuse, LightAmbient, MaterialDiffuse, MaterialEmissive, Ambient,
    VertexKey0, VertexKey1, AlphaTest, LodBias, StageColor0, StageAlpha0, StageColor1, StageAlpha1,
    DirectC0, DirectC1 = DirectC0 + 8, DirectBump = DirectC1 + 8,
    FinalC0 = DirectBump + 4, FinalC1, FogColor, FinalAbcd, FinalEfg, Settings, Extras, TextureModes, VectorCount
};
static_assert(VectorCount == 42);
}
void upload_draw_uniforms(const gl::Functions& gl, const FixedProgram& p, const DrawCall& d) {
    auto& cache = p.uniforms;
    const auto vec = [&](size_t slot, gl::GLint location, const float* values) {
        if (location != -1 && cache.vectors[slot].changed(values)) gl.Uniform4fv(location, 1, values);
    };
    const auto matrix = [&](size_t slot, gl::GLint location, const float* values) {
        if (location != -1 && cache.blocks[slot].changed(values)) gl.UniformMatrix4fv(location, 1, 0, values);
    };
    const auto array = [&](size_t slot, gl::GLint location, const float* values) {
        if (location != -1 && cache.arrays[slot].changed(values)) gl.Uniform4fv(location, 8, values);
    };
    const auto& v = d.vertex_uniforms;
    // D3D row-major matrices retain the existing GLES2 transpose=false upload.
    matrix(0, p.world_view_proj, v.world_view_proj);
    matrix(1, p.world_view, v.world_view);
    matrix(2, p.tex_matrix[0], v.tex_matrix[0]);
    matrix(3, p.tex_matrix[1], v.tex_matrix[1]);
    vec(LightDirection, p.light_direction, v.light_direction);
    vec(LightDiffuse, p.light_diffuse, v.light_diffuse);
    vec(LightAmbient, p.light_ambient, v.light_ambient);
    vec(MaterialDiffuse, p.material_diffuse, v.material_diffuse);
    vec(MaterialEmissive, p.material_emissive, v.material_emissive);
    vec(Ambient, p.ambient, v.ambient);
    const auto key = vertex_key_inputs(detail::vertex_key_uniforms(d.program, d.layout));
    vec(VertexKey0, p.vertex_key0, key.key0);
    vec(VertexKey1, p.vertex_key1, key.key1);
    const auto stages = stage_inputs(detail::pixel_key_uniforms(d.program), d.pixel_uniforms);
    vec(AlphaTest, p.alpha_test, stages.alpha_test);
    float bias[4];
    lod_bias_inputs(d, bias);
    vec(LodBias, p.lod_bias, bias);
    if (!d.program.combiners) {
        vec(StageColor0, p.stage_color[0], stages.color[0]);
        vec(StageAlpha0, p.stage_alpha[0], stages.alpha[0]);
        vec(StageColor1, p.stage_color[1], stages.color[1]);
        vec(StageAlpha1, p.stage_alpha[1], stages.alpha[1]);
        return;
    }
    const auto& c = d.combiner;
    if (p.specialized) {
        for (size_t i = 0; i < 8; ++i) {
            vec(DirectC0 + i, p.direct_c0[i], c.c0[i]);
            vec(DirectC1 + i, p.direct_c1[i], c.c1[i]);
        }
        for (size_t i = 0; i < 4; ++i) vec(DirectBump + i, p.direct_bump[i], c.bump[i]);
    } else {
        if (p.rgb_inputs != -1 || p.alpha_inputs != -1 || p.rgb_outputs != -1 || p.alpha_outputs != -1 ||
            p.final_abcd != -1 || p.final_efg != -1 || p.combiner_settings != -1 || p.combiner_extras != -1 ||
            p.texture_modes != -1) {
            const auto in = combiner_inputs(c);
            array(0, p.rgb_inputs, &in.rgb_inputs[0][0]);
            array(1, p.alpha_inputs, &in.alpha_inputs[0][0]);
            array(2, p.rgb_outputs, &in.rgb_outputs[0][0]);
            array(3, p.alpha_outputs, &in.alpha_outputs[0][0]);
            vec(FinalAbcd, p.final_abcd, in.final_abcd);
            vec(FinalEfg, p.final_efg, in.final_efg);
            vec(Settings, p.combiner_settings, in.settings);
            vec(Extras, p.combiner_extras, in.extras);
            vec(TextureModes, p.texture_modes, in.texture_modes);
        }
        array(4, p.stage_c0, &c.c0[0][0]);
        array(5, p.stage_c1, &c.c1[0][0]);
        if (p.bump != -1 && cache.blocks[4].changed(&c.bump[0][0])) gl.Uniform4fv(p.bump, 4, &c.bump[0][0]);
    }
    vec(FinalC0, p.final_c0, c.final_c0);
    vec(FinalC1, p.final_c1, c.final_c1);
    vec(FogColor, p.fog_color, c.fog_color);
}
}
