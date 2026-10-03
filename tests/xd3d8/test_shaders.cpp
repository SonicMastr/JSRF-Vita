// Shader handles and constants (spec M3a §4.3; notes §D, §2.2).
#include <doctest/doctest.h>

#include <cstring>

#include "d3d_fixture.h"
#include "shaders.h"

using namespace xd3d8;

namespace {

// A tiny XVS program: header {type 0x2078, 2 instructions}, then 2 x 16 bytes (Ghidra 0x0018FF90: the type is the
// header's low 16 bits, the instruction count its high 16 bits; the microcode is the 4-byte header plus count * 16).
const DWORD kProgram[] = {0x00022078, 1, 2, 3, 4, 5, 6, 7, 8};
// A declaration: one stream, one register, then D3DVSD_END.
const DWORD kDeclaration[] = {0x20000000, 0x40020000, 0xFFFFFFFF};
// A declaration with a D3DVSD_CONST token (type 4, count 1) whose four data dwords include 0xFFFFFFFF: the parser
// (0x0018FCF0, 0x0018FE90) skips count * 4 dwords after the token, so the first 0xFFFFFFFF is not the end.
const DWORD kDeclarationWithConstant[] = {0x20000000, 0x82000000, 0xFFFFFFFF, 1, 2, 3, 0xFFFFFFFF};

}  // namespace

TEST_CASE("CreateVertexShader returns a bit-0 handle whose record holds copies of the declaration and program") {
    D3dFixture f;
    create_jsrf_device();
    DWORD handle = 0;
    REQUIRE(D3DDevice_CreateVertexShader(kDeclaration, kProgram, &handle, 0) == kS_OK);
    CHECK((handle & 1) == 1);
    CHECK(handle < 0x80000000u);
    const detail::VertexShaderRecord* rec = detail::vertex_shader(handle);
    REQUIRE(rec);
    CHECK(rec->declaration.size() == 3);   // up to and including D3DVSD_END
    CHECK(rec->microcode.size() == 9);     // header + 2 instructions of 4 dwords
    CHECK(rec->microcode[8] == 8);
    D3DDevice_SetVertexShader(handle);
    CHECK(detail::device().state.vertex_shader == handle);
    D3DDevice_SetVertexShader(0x1C4);   // an FVF code (0x00151862): bit 0 clear, accepted as is
    CHECK(detail::device().state.vertex_shader == 0x1C4);
    CHECK(detail::vertex_shader(0x1C4) == nullptr);
    D3DDevice_DeleteVertexShader(handle);
}

TEST_CASE("a deleted vertex-shader handle is forgotten") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device();
    DWORD handle = 0;
    REQUIRE(D3DDevice_CreateVertexShader(kDeclaration, kProgram, &handle, 0) == kS_OK);
    D3DDevice_DeleteVertexShader(handle);
    CHECK(detail::vertex_shader(handle) == nullptr);
    CHECK(count_log_lines_starting_with("vertex_shader") == 1);   // warn_once: not a handle xd3d8 holds any more
}

TEST_CASE("constant data inside a declaration does not end it early") {
    D3dFixture f;
    create_jsrf_device();
    DWORD handle = 0;
    REQUIRE(D3DDevice_CreateVertexShader(kDeclarationWithConstant, kProgram, &handle, 0) == kS_OK);
    REQUIRE(detail::vertex_shader(handle));
    CHECK(detail::vertex_shader(handle)->declaration.size() == 7);
    D3DDevice_DeleteVertexShader(handle);
}

TEST_CASE("SetVertexShader ORs the dirty bits of 0x00190490") {
    D3dFixture f;
    create_jsrf_device();
    D3DDevice_SetVertexShader(0x1C4);
    CHECK((f.shadow(0x0019DED8) & (0x70 | 0x400 | 0x1200)) == (0x70 | 0x400 | 0x1200));
}

TEST_CASE("CreatePixelShader copies the definition; SetPixelShader mirrors it into D3D_g_RenderState") {
    D3dFixture f;
    create_jsrf_device();
    uint8_t def[0xF0];
    for (int i = 0; i < 0xF0; ++i) def[i] = uint8_t(i);
    DWORD handle = 0;
    REQUIRE(D3DDevice_CreatePixelShader(def, &handle) == kS_OK);
    CHECK((handle & 1) == 0);
    REQUIRE(detail::pixel_shader(handle));
    CHECK(std::memcmp(detail::pixel_shader(handle)->definition, def, 0xF0) == 0);
    D3DDevice_SetPixelShader(handle);
    // 0x00199BE0: memcpy(0x19E0E0, def, 0x39 * 4), [0x19E2B4] = def[0xD8].
    for (uint32_t i = 0; i < 0x39; ++i) {
        uint32_t expected;
        std::memcpy(&expected, def + i * 4, 4);
        CHECK(f.shadow(0x0019E0E0 + i * 4) == expected);
    }
    uint32_t mode;
    std::memcpy(&mode, def + 0xD8, 4);
    CHECK(f.shadow(0x0019E2B4) == mode);
    CHECK((f.shadow(0x0019DED8) & 0x4000) != 0);
    D3DDevice_SetPixelShader(0);   // 0x00153788 passes a literal 0
    CHECK((f.shadow(0x0019DED8) & 0x4800) == 0x4800);
    CHECK(detail::device().state.pixel_shader == 0);
    D3DDevice_DeletePixelShader(handle);
}

TEST_CASE("SetPixelShader(0) adds 0x2000 only after a shader whose def[0x20] | def[0x24] was non-zero") {
    D3dFixture f;
    create_jsrf_device();
    // Before any shader: device+0x374 is 0, so only 0x4800.
    D3DDevice_SetPixelShader(0);
    CHECK(f.shadow(0x0019DED8) == 0x4800);
    uint8_t def[0xF0] = {};
    DWORD handle = 0;
    REQUIRE(D3DDevice_CreatePixelShader(def, &handle) == kS_OK);
    D3DDevice_SetPixelShader(handle);   // def[0x20] | def[0x24] == 0: device+0x374 stays 0
    D3DDevice_SetPixelShader(0);
    CHECK((f.shadow(0x0019DED8) & 0x2000) == 0);
    def[0x24] = 1;
    DWORD handle2 = 0;
    REQUIRE(D3DDevice_CreatePixelShader(def, &handle2) == kS_OK);
    D3DDevice_SetPixelShader(handle2);   // 0x00199C65: device+0x374 = def[0x24] | def[0x20]
    D3DDevice_SetPixelShader(0);
    CHECK((f.shadow(0x0019DED8) & 0x2000) == 0x2000);
    D3DDevice_DeletePixelShader(handle);
    D3DDevice_DeletePixelShader(handle2);
}

TEST_CASE("a pixel-shader handle xd3d8 did not issue is treated as none") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device();
    CHECK(detail::pixel_shader(0x1234) == nullptr);
    CHECK(count_log_lines_starting_with("pixel_shader") == 1);
}

TEST_CASE("shader constants are stored at their registers") {
    D3dFixture f;
    create_jsrf_device();
    const float c[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    D3DDevice_SetVertexShaderConstant(-96, c, 2);   // c[-96] is the first NV2A constant
    CHECK(detail::device().state.vs_constants[0][0] == 1.0f);
    CHECK(detail::device().state.vs_constants[1][3] == 8.0f);
    D3DDevice_SetVertexShaderConstant(95, c, 1);
    CHECK(detail::device().state.vs_constants[191][2] == 3.0f);
    D3DDevice_SetPixelShaderConstant(2, c, 1);
    CHECK(detail::device().state.ps_constants[2][1] == 2.0f);
}

TEST_CASE("shader constants outside the register files are ignored with a warning") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device();
    const float c[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    D3DDevice_SetVertexShaderConstant(95, c, 2);   // c[96] does not exist
    D3DDevice_SetPixelShaderConstant(15, c, 2);    // c16 does not exist
    CHECK(detail::device().state.vs_constants[191][0] == 0.0f);
    CHECK(detail::device().state.ps_constants[15][0] == 0.0f);
    CHECK(count_log_lines_starting_with("D3DDevice_SetVertexShaderConstant") == 1);
    CHECK(count_log_lines_starting_with("D3DDevice_SetPixelShaderConstant") == 1);
}
