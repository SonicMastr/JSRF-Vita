// What the GLES2 backend requires of its driver, and what it believes of vitaGL (spec M13 §3, M15;
// libs/rhi/src/gles2/gl_driver.h, programs.h). Pure functions: no GPU.
#include <doctest/doctest.h>

#include <string>
#include <cstring>
#include <limits>

#include "gles2/gl_driver.h"
#include "gles2/programs.h"
#include "gles2/vita_data_pool.h"
#include "gles2/draw_buffers.h"
#include "gles2/vita_compressed_tail.h"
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

namespace {
struct DrawBufferGl {
    struct Upload { rhi::gl::GLenum target; rhi::gl::GLuint buffer; std::vector<uint8_t> bytes; };
    rhi::gl::GLuint vertex = 0, index = 0;
    std::vector<Upload> uploads;
    void BindBuffer(rhi::gl::GLenum target, rhi::gl::GLuint buffer) {
        if (target == rhi::gl::ARRAY_BUFFER) vertex = buffer;
        else { REQUIRE(target == rhi::gl::ELEMENT_ARRAY_BUFFER); index = buffer; }
    }
    void BufferData(rhi::gl::GLenum target, rhi::gl::GLsizeiptr size, const void* data, rhi::gl::GLenum usage) {
        REQUIRE(size > 0);
        REQUIRE(data != nullptr);
        CHECK(usage == rhi::gl::STREAM_DRAW);
        const auto* bytes = static_cast<const uint8_t*>(data);
        uploads.push_back({target, target == rhi::gl::ARRAY_BUFFER ? vertex : index,
                           std::vector<uint8_t>(bytes, bytes + size)});
    }
};
}

TEST_CASE("Vita draw relocation keeps shader offsets stable and uploads exact vertex and index bytes") {
    rhi::FrameList frame;
    (void)frame.allocate(19);
    rhi::DrawCall draw;
    const uint8_t vertices[] = {1, 2, 3, 4, 5, 6, 7, 8};
    const uint16_t indices[] = {3, 1, 2};
    draw.vertices = frame.append(vertices, sizeof vertices);
    draw.indices = frame.append(indices, sizeof indices);
    draw.first = 1;
    DrawBufferGl gl;
    auto binding = bind_draw_buffers(gl, kVitaGlDriver, frame, draw, 11, 12);
    CHECK(binding.vertex_offset == 0);
    CHECK(binding.index_offset + draw.first * 2 == 2);
    REQUIRE(gl.uploads.size() == 2);
    CHECK(gl.uploads[0].buffer == 11);
    CHECK(gl.uploads[0].bytes == std::vector<uint8_t>(vertices, vertices + sizeof vertices));
    CHECK(gl.uploads[1].buffer == 12);
    const auto* index_bytes = reinterpret_cast<const uint8_t*>(indices);
    CHECK(gl.uploads[1].bytes == std::vector<uint8_t>(index_bytes, index_bytes + sizeof indices));
    (void)frame.allocate(65540);
    draw.vertices = frame.append(vertices, sizeof vertices);
    draw.indices = {};
    binding = bind_draw_buffers(gl, kVitaGlDriver, frame, draw, 11, 12);
    CHECK(binding.vertex_offset == 0);
    REQUIRE(gl.uploads.size() == 3);
    CHECK(gl.uploads.back().bytes == gl.uploads.front().bytes);
    CHECK(draw.first == 1); // DrawArrays still applies its original first vertex.
}

TEST_CASE("desktop draw buffers keep frame offsets without per-draw uploads") {
    rhi::FrameList frame;
    rhi::DrawCall draw;
    draw.vertices = frame.allocate(32);
    draw.indices = frame.allocate(8);
    DrawBufferGl gl;
    auto binding = bind_draw_buffers(gl, kDesktopDriver, frame, draw, 11, 12);
    CHECK(binding.vertex_offset == draw.vertices.offset);
    CHECK(binding.index_offset == draw.indices.offset);
    CHECK(gl.vertex == 11);
    CHECK(gl.index == 11);
    CHECK(gl.uploads.empty());
}

TEST_CASE("compressed Vita mip tails copy every block with odd pointers and source padding") {
    for (const uint32_t block : {8u, 16u}) {
        for (const auto& dimensions : {std::pair<uint32_t, uint32_t>{0, 0}, {0, 4}, {4, 0}}) {
            const uint32_t row_bytes = (dimensions.first ? dimensions.first : 1) * block;
            const uint32_t rows = dimensions.second ? dimensions.second : 1;
            for (const uint32_t stride : {2u, row_bytes + 7}) {
                const auto layout = compressed_tail_layout(dimensions.first, dimensions.second, block, int32_t(stride));
                REQUIRE(bool(layout));
                const uint32_t pitch = std::max(stride, row_bytes);
                std::vector<uint8_t> source(pitch * rows + 2, 0xCC);
                std::vector<uint8_t> destination(row_bytes * rows + 2, 0xA5);
                for (uint32_t row = 0; row < rows; ++row)
                    for (uint32_t byte = 0; byte < row_bytes; ++byte)
                        source[1 + row * pitch + byte] = uint8_t(row * row_bytes + byte);
                copy_compressed_tail(layout, source.data() + 1, destination.data() + 1);
                CHECK(destination.front() == 0xA5);
                CHECK(destination.back() == 0xA5);
                for (uint32_t byte = 0; byte < row_bytes * rows; ++byte)
                    CHECK(destination[byte + 1] == uint8_t(byte));
                CHECK(source.front() == 0xCC);
                CHECK(source.back() == 0xCC);
            }
        }
    }
}

TEST_CASE("compressed Vita tail handling declines normal transfers and unknown extents") {
    CHECK_FALSE(bool(compressed_tail_layout(1, 1, 8, 8)));
    CHECK_FALSE(bool(compressed_tail_layout(0, 1, 32, 32)));
    CHECK_FALSE(bool(compressed_tail_layout(0, 1025, 8, 8)));
    CHECK_FALSE(bool(compressed_tail_layout(1025, 0, 16, 16400)));
    CHECK_FALSE(bool(compressed_tail_layout(0, 1, 8, -1)));
    CHECK_FALSE(bool(compressed_tail_layout(0, 1, 8, std::numeric_limits<int32_t>::max())));
}

TEST_CASE("Vita temporary uploads remain aligned after mixed pool reservations") {
    alignas(16) uint8_t pool[512] = {};
    size_t cursor = 5; // The installed pool advances by bytes, including odd preceding allocations.
    struct Payload { uint8_t* bytes; uint32_t size; uint8_t value; };
    std::vector<Payload> payloads;
    auto allocate = [&](uint32_t size) -> void* {
        REQUIRE(cursor + size <= sizeof pool);
        auto* result = pool + cursor;
        cursor += size;
        return result;
    };
    uint8_t value = 1;
    for (uint32_t size : {1u, 4u, 8u, 12u, 128u}) {
        auto* bytes = static_cast<uint8_t*>(reserve_aligned_vita_data(allocate, size));
        REQUIRE(bytes != nullptr);
        CHECK((reinterpret_cast<uintptr_t>(bytes) & 15) == 0);
        CHECK(bytes + size <= pool + cursor);
        std::memset(bytes, value, size);
        payloads.push_back({bytes, size, value++});
    }
    for (const auto& payload : payloads)
        for (uint32_t i = 0; i < payload.size; ++i) CHECK(payload.bytes[i] == payload.value);
}

TEST_CASE("Vita temporary upload alignment handles exhaustion and size overflow") {
    bool called = false;
    auto exhausted = [&](uint32_t) -> void* { called = true; return nullptr; };
    CHECK(reserve_aligned_vita_data(exhausted, 128) == nullptr);
    CHECK(called);
    called = false;
    CHECK(reserve_aligned_vita_data(exhausted, std::numeric_limits<uint32_t>::max()) == nullptr);
    CHECK_FALSE(called);
}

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
    CHECK(kVitaGlDriver.supports_rcc_zero_clamp);
    CHECK_FALSE(kDesktopDriver.supports_rcc_zero_clamp);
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
