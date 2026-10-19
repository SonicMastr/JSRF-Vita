// Shader handles and constants (spec M3a §4.3; notes §D, §2.2).
#include <doctest/doctest.h>

#include <xkrnl/functions.h>

#include <cstring>
#include <vector>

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
    REQUIRE(D3DDevice_CreateVertexShader(g_as<DWORD>(kDeclaration), g_as<DWORD>(kProgram), g(&handle), 0) == kS_OK);
    CHECK((handle & 1) == 1);
    CHECK(handle < 0x80000000u);
    const detail::VertexShaderState* rec = detail::vertex_shader(handle);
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

TEST_CASE("shader records in the pool have Xbox sizes on every host (spec M14-D4)") {
    D3dFixture f;
    create_jsrf_device();
    // A vertex shader's pool record is 16 bytes (a magic and the usage); its declaration, microcode and decoded program
    // are host state, found again from the record's guest address. A pixel shader's record is the 0xF0-byte
    // D3DPIXELSHADERDEF copy. Both are the same on x86 and x64: nothing in them is sized by a host type.
    DWORD vs = 0;
    REQUIRE(D3DDevice_CreateVertexShader(g_as<DWORD>(kDeclaration), g_as<DWORD>(kProgram), g(&vs), 7) == kS_OK);
    CHECK(xkrnl::ExQueryPoolBlockSize(vs & ~1u) == 16);
    const auto* record = xmem::host<detail::VertexShaderRecord>(vs & ~1u);
    CHECK(record->Magic == detail::kVertexShaderMagic);
    CHECK(record->Usage == 7);
    const detail::VertexShaderState* state = detail::vertex_shader(vs);
    REQUIRE(state);
    CHECK(state->handle == vs);
    CHECK(state->microcode.size() == 9);
    uint8_t def[0xF0] = {};
    DWORD ps = 0;
    REQUIRE(D3DDevice_CreatePixelShader(g_as<BYTE>(def), g(&ps)) == kS_OK);
    CHECK(xkrnl::ExQueryPoolBlockSize(ps) == 0xF0);
    D3DDevice_DeleteVertexShader(vs);
    D3DDevice_DeletePixelShader(ps);
    CHECK(xkrnl::ExQueryPoolBlockSize(vs & ~1u) == 0);   // the record went back to the pool
    CHECK(xkrnl::ExQueryPoolBlockSize(ps) == 0);
}

TEST_CASE("a deleted vertex-shader handle is forgotten") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device();
    DWORD handle = 0;
    REQUIRE(D3DDevice_CreateVertexShader(g_as<DWORD>(kDeclaration), g_as<DWORD>(kProgram), g(&handle), 0) == kS_OK);
    REQUIRE(detail::vertex_shader(handle));   // found once: the lookup now remembers it (shaders.cpp)
    D3DDevice_DeleteVertexShader(handle);
    CHECK(detail::vertex_shader(handle) == nullptr);
    CHECK(count_log_lines_starting_with("vertex_shader") == 1);   // warn_once: not a handle xd3d8 holds any more
}

TEST_CASE("the remembered vertex shader follows the handle asked for, and a new shader at a freed record") {
    D3dFixture f;
    create_jsrf_device();
    DWORD a = 0, b = 0;
    REQUIRE(D3DDevice_CreateVertexShader(g_as<DWORD>(kDeclaration), g_as<DWORD>(kProgram), g(&a), 0) == kS_OK);
    REQUIRE(D3DDevice_CreateVertexShader(g_as<DWORD>(kDeclarationWithConstant), g_as<DWORD>(kProgram), g(&b), 0) ==
            kS_OK);
    const detail::VertexShaderState* state_a = detail::vertex_shader(a);
    const detail::VertexShaderState* state_b = detail::vertex_shader(b);
    REQUIRE(state_a);
    REQUIRE(state_b);
    CHECK(state_a != state_b);
    CHECK(detail::vertex_shader(a) == state_a);   // after b's lookup
    CHECK(detail::vertex_shader(a) == state_a);   // remembered
    CHECK(detail::vertex_shader(b) == state_b);
    CHECK(state_a->handle == a);
    CHECK(state_b->handle == b);
    // A shader deleted while remembered, and a new one made (the pool may give it the freed record, and so the same
    // handle): the lookup finds the new state, never the deleted one.
    D3DDevice_DeleteVertexShader(b);
    DWORD c = 0;
    REQUIRE(D3DDevice_CreateVertexShader(g_as<DWORD>(kDeclaration), g_as<DWORD>(kProgram), g(&c), 0) == kS_OK);
    const detail::VertexShaderState* state_c = detail::vertex_shader(c);
    REQUIRE(state_c);
    CHECK(state_c->handle == c);
    CHECK(state_c->declaration.size() == 3);   // c's declaration, not b's 7 dwords
    // Several shaders alternating, as heavy's draws do: each lookup names its own state every time.
    std::vector<DWORD> handles;
    for (int i = 0; i < 24; ++i) {
        DWORD h = 0;
        REQUIRE(D3DDevice_CreateVertexShader(g_as<DWORD>(kDeclaration), g_as<DWORD>(kProgram), g(&h), 0) == kS_OK);
        handles.push_back(h);
    }
    for (int round = 0; round < 3; ++round)
        for (const DWORD h : handles) {
            const detail::VertexShaderState* state = detail::vertex_shader(h);
            REQUIRE(state);
            CHECK(state->handle == h);
        }
    for (const DWORD h : handles) D3DDevice_DeleteVertexShader(h);
}

TEST_CASE("constant data inside a declaration does not end it early") {
    D3dFixture f;
    create_jsrf_device();
    DWORD handle = 0;
    REQUIRE(D3DDevice_CreateVertexShader(g_as<DWORD>(kDeclarationWithConstant), g_as<DWORD>(kProgram), g(&handle), 0) == kS_OK);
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
    REQUIRE(D3DDevice_CreatePixelShader(g_as<BYTE>(def), g(&handle)) == kS_OK);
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
    f.clear_dirty();   // the default state's setters OR their own bits at CreateDevice
    // Before any shader: device+0x374 is 0, so only 0x4800.
    D3DDevice_SetPixelShader(0);
    CHECK(f.shadow(0x0019DED8) == 0x4800);
    uint8_t def[0xF0] = {};
    DWORD handle = 0;
    REQUIRE(D3DDevice_CreatePixelShader(g_as<BYTE>(def), g(&handle)) == kS_OK);
    D3DDevice_SetPixelShader(handle);   // def[0x20] | def[0x24] == 0: device+0x374 stays 0
    D3DDevice_SetPixelShader(0);
    CHECK((f.shadow(0x0019DED8) & 0x2000) == 0);
    def[0x24] = 1;
    DWORD handle2 = 0;
    REQUIRE(D3DDevice_CreatePixelShader(g_as<BYTE>(def), g(&handle2)) == kS_OK);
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
    D3DDevice_SetVertexShaderConstant(-96, g_as<float>(c), 2);   // c[-96] is the first NV2A constant
    CHECK(detail::device().back_recorder.state().vs_constants[0][0] == 1.0f);
    CHECK(detail::device().back_recorder.state().vs_constants[1][3] == 8.0f);
    D3DDevice_SetVertexShaderConstant(95, g_as<float>(c), 1);
    CHECK(detail::device().back_recorder.state().vs_constants[191][2] == 3.0f);
    D3DDevice_SetPixelShaderConstant(2, g_as<float>(c), 1);
    CHECK(detail::device().state.ps_constants[2][1] == 2.0f);
}

TEST_CASE("shader constants outside the register files are ignored with a warning") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device();
    const float c[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    D3DDevice_SetVertexShaderConstant(95, g_as<float>(c), 2);   // c[96] does not exist
    D3DDevice_SetPixelShaderConstant(15, g_as<float>(c), 2);    // c16 does not exist
    CHECK(detail::device().back_recorder.state().vs_constants[191][0] == 0.0f);
    CHECK(detail::device().state.ps_constants[15][0] == 0.0f);
    CHECK(count_log_lines_starting_with("D3DDevice_SetVertexShaderConstant") == 1);
    CHECK(count_log_lines_starting_with("D3DDevice_SetPixelShaderConstant") == 1);
}

namespace {

void set_definition_dword(uint8_t* definition, uint32_t offset, uint32_t value) {
    std::memcpy(definition + offset, &value, 4);
}

}  // namespace

TEST_CASE("SetPixelShaderConstant writes the render-state slots the current shader maps the register to") {
    D3dFixture f;
    create_jsrf_device();
    uint8_t def[0xF0] = {};
    // Register 3 is mapped by PSC0Mapping (def+0xE4) nibbles 0 and 5 (-> states 0x0A and 0x0F), PSC1Mapping (def+0xE8)
    // nibble 7 (-> state 0x19) and PSFinalCombinerConstants (def+0xEC) nibble 1 (-> state 0x2C). Register 4 is mapped
    // by PSC0Mapping nibble 2 (-> state 0x0C) only.
    set_definition_dword(def, 0xE4, 0x00300403);
    set_definition_dword(def, 0xE8, 0x30000000);
    set_definition_dword(def, 0xEC, 0x00000030);
    DWORD handle = 0;
    REQUIRE(D3DDevice_CreatePixelShader(g_as<BYTE>(def), g(&handle)) == kS_OK);
    D3DDevice_SetPixelShader(handle);
    const uint32_t dirty_before = f.shadow(0x0019DED8);

    // 0x00199F29-0x00199F43: D3DCOLOR_ARGB(a, r, g, b), each channel (int)(clamp(v, 0, 1) * 255 + 0.5) (CVTTSS2SI
    // 0x00192A80); x -> R, y -> G, z -> B, w -> A. 0.5 * 255 + 0.5 = 128.0 exactly, 0.25 * 255 + 0.5 = 64.25.
    const float c3[4] = {1.0f, 0.5f, 0.0f, 0.25f};
    D3DDevice_SetPixelShaderConstant(3, g_as<float>(c3), 1);
    for (uint32_t state : {0x0Au, 0x0Fu, 0x19u, 0x2Cu}) CHECK(f.shadow(0x0019E0E0 + state * 4) == 0x40FF8000u);
    CHECK(f.shadow(0x0019E0E0 + 0x0B * 4) == 0);   // not mapped to register 3
    CHECK(f.shadow(0x0019E0E0 + 0x0C * 4) == 0);   // mapped to register 4, not written yet
    CHECK(f.shadow(0x0019DED8) == dirty_before);   // SetRenderStateNotInline ORs no dirty bit below state 0x52

    // Out-of-range values clamp to [0, 1]: 2 -> 255, -1 -> 0, 0.2 * 255 + 0.5 = 51.5 truncates to 51.
    const float c4[4] = {2.0f, -1.0f, 0.2f, 1.0f};
    D3DDevice_SetPixelShaderConstant(4, g_as<float>(c4), 1);
    CHECK(f.shadow(0x0019E0E0 + 0x0C * 4) == 0xFFFF0033u);
    CHECK(f.shadow(0x0019E0E0 + 0x0A * 4) == 0x40FF8000u);   // register 3's slots are untouched

    // A count of 2 handles each register in turn (EBP++ at 0x0019A01D).
    const float both[8] = {0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f};
    D3DDevice_SetPixelShaderConstant(3, g_as<float>(both), 2);
    CHECK(f.shadow(0x0019E0E0 + 0x0A * 4) == 0x00000000u);
    CHECK(f.shadow(0x0019E0E0 + 0x0C * 4) == 0xFFFFFFFFu);
    CHECK(detail::device().state.ps_constants[4][0] == 1.0f);
    D3DDevice_DeletePixelShader(handle);
}

TEST_CASE("SetPixelShaderConstant without a pixel shader warns, skips the render-state slots and keeps the constant") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device();
    const float c[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    D3DDevice_SetPixelShaderConstant(3, g_as<float>(c), 1);
    CHECK(count_log_lines_starting_with("D3DDevice_SetPixelShaderConstant") == 1);
    CHECK(detail::device().state.ps_constants[3][0] == 1.0f);
    CHECK(f.shadow(0x0019E0E0 + 0x0A * 4) == 0);
}
