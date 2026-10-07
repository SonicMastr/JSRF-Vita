// What the GLES2 backend requires of its driver, and what it believes of vitaGL (spec M13 §3, M15;
// libs/rhi/src/gles2/gl_driver.h, programs.h). Pure functions: no GPU.
#include <doctest/doctest.h>

#include <string>

#include "gles2/gl_driver.h"
#include "gles2/programs.h"
#include "rhi_test_helpers.h"

using namespace rhi::gles2;

namespace {

// vitaGL's GL_EXTENSIONS, from the fixed list in libvitaGL.a's get_info.o: S3TC and packed depth-stencil, but no
// GL_EXT_blend_minmax.
const char kVitaGlExtensions[] =
    "GL_AMD_compressed_ATC_texture GL_ARB_fragment_shader GL_ARB_framebuffer_object GL_ARB_get_program_binary "
    "GL_EXT_packed_depth_stencil GL_EXT_texture_compression_dxt1 GL_EXT_texture_compression_dxt3 "
    "GL_EXT_texture_compression_s3tc GL_OES_depth24 GL_OES_packed_depth_stencil GL_OES_texture_npot "
    "GL_WIN_phong_shading";

const char kDesktopExtensions[] =
    "GL_EXT_texture_compression_s3tc GL_OES_packed_depth_stencil GL_EXT_blend_minmax GL_OES_depth24";

}  // namespace

TEST_CASE("the combiner program needs 62 fragment uniform vectors, counted from its sources") {
    CHECK(uniform_vectors("uniform vec4 a;\nuniform vec4 b[8];   // eight\n  uniform mat4 m;\n") == 13);
    CHECK(uniform_vectors("uniform sampler2D t;\n// uniform vec4 commented;\nvec4 notuniform;\n") == 0);
    CHECK(uniform_vectors("uniform float f;\nuniform vec2 g[3];\n") == 4);
    // lod_bias, the 6 per-stage arrays of 8, final_c0, final_c1, fog_color, bump[4], final_abcd, final_efg,
    // combiner_settings, combiner_extras, texture_modes, and alpha_test.
    CHECK(combiner_fragment_vectors() == 1 + 48 + 3 + 4 + 5 + 1);
}

TEST_CASE("a desktop driver must list every extension the backend uses and fit the combiner program's uniforms") {
    const int needed = combiner_fragment_vectors();
    CHECK(check_driver(kDesktopDriver, kDesktopExtensions, needed) == "");
    CHECK(check_driver(kDesktopDriver, "GL_EXT_texture_compression_s3tc GL_OES_packed_depth_stencil", needed) ==
          "the OpenGL ES 2.0 driver lacks GL_EXT_blend_minmax");
    CHECK(check_driver(kDesktopDriver, "GL_EXT_blend_minmax GL_OES_packed_depth_stencil", needed) ==
          "the OpenGL ES 2.0 driver lacks GL_EXT_texture_compression_s3tc");
    CHECK(check_driver(kDesktopDriver, kDesktopExtensions, needed - 1) ==
          "the OpenGL ES 2.0 driver lacks fragment uniform vectors: it has 61, the combiner program needs 62");
    // The GPU tests skip on what the machine lacks, and fail on what the backend gets wrong.
    CHECK(rhi_test::gles2_unavailable(check_driver(kDesktopDriver, "", needed)));
    CHECK(rhi_test::gles2_unavailable("the OpenGL ES 2.0 context has no glClear"));
    CHECK_FALSE(rhi_test::gles2_unavailable("uniform rgb_inputs of the combiner pixel program is not found (location -1)"));
}

TEST_CASE("vitaGL is checked only for what it reports truthfully") {
    // It implements GL_MIN and GL_MAX without listing GL_EXT_blend_minmax, and reports 16 fragment uniform vectors
    // whatever the SGX allows (gl_driver.h).
    CHECK(check_driver(kVitaGlDriver, kVitaGlExtensions, 16) == "");
    CHECK(check_driver(kVitaGlDriver, "GL_OES_packed_depth_stencil", 16) ==
          "the OpenGL ES 2.0 driver lacks GL_EXT_texture_compression_s3tc");
    CHECK_FALSE(kVitaGlDriver.accepts_dither);
    CHECK_FALSE(kVitaGlDriver.keeps_depth_across_attach);
    CHECK(kDesktopDriver.accepts_dither);
    CHECK(kDesktopDriver.keeps_depth_across_attach);
}

TEST_CASE("uniforms are looked up by bare names, and a program missing one fails naming it") {
    FixedProgram program;
    // vitaGL's glGetUniformLocation (custom_shaders.o) passes a name to sceGxmProgramFindParameterByName, which knows
    // an array by its bare name only, so no lookup may carry a subscript.
    for (const ProgramKind kind : {ProgramKind::Stages, ProgramKind::Combiners}) {
        for (const UniformSlot& slot : uniform_slots(program, kind)) {
            INFO(slot.name);
            CHECK(std::string(slot.name).find('[') == std::string::npos);
        }
    }
    // Every location found, some of them negative: vitaGL's locations are negated pointers, so only -1 means none.
    int next = -2;
    for (const UniformSlot& slot : uniform_slots(program, ProgramKind::Combiners)) *slot.location = next--;
    CHECK(missing_uniform(program, ProgramKind::Combiners) == "");
    program.rgb_inputs = -1;
    CHECK(missing_uniform(program, ProgramKind::Combiners) == "rgb_inputs");
    // The stage program reads no combiner uniform, and only stage textures 0 and 1.
    CHECK(missing_uniform(program, ProgramKind::Stages) == "stage_color0");
    program.stage_color[0] = program.stage_color[1] = program.stage_alpha[0] = program.stage_alpha[1] = 7;
    program.stage_texture[2] = program.stage_texture[3] = -1;
    CHECK(missing_uniform(program, ProgramKind::Stages) == "");
}
