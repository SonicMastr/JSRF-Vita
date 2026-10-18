// Vertex-shader declarations: which stream bytes feed which input register (spec M3b §4.5 "Inputs"; facts §3, §4).
// Token layout: XDK 4134 D3DVSD (Cxbx XbD3D8Types.h X_D3DVSD_*): STREAM(s) = 0x20000000 | s,
// REG(r, type) = 0x40000000 | type << 16 | r, SKIP(n dwords) = 0x50000000 | n << 16,
// SKIPBYTES(n) = 0x58000000 | n << 16, END = 0xFFFFFFFF.
#include <doctest/doctest.h>

#include <cstring>
#include <vector>

#include <xd3d8_back/declaration.h>

using namespace xd3d8;
using xd3d8::detail::ShaderInputs;

namespace {

void check_register(const ShaderInputs& in, int i, int reg, int type, int offset) {
    CAPTURE(i);
    CHECK(int(in.registers[i].reg) == reg);
    CHECK(int(in.registers[i].type) == type);
    CHECK(int(in.registers[i].offset) == offset);
}

}  // namespace

TEST_CASE("parse_declaration lays out vs144's declaration") {
    // Survey §3: v0 = FLOAT3, v1 = FLOAT3, v2 = FLOAT2, 32 bytes.
    const std::vector<DWORD> tokens = {0x20000000, 0x40320000, 0x40320001, 0x40220002, 0xFFFFFFFF};
    ShaderInputs in;
    DWORD bad = 0;
    REQUIRE(detail::parse_declaration(tokens, in, bad));
    CHECK(in.count == 3);
    check_register(in, 0, 0, 0x32, 0);
    check_register(in, 1, 1, 0x32, 12);
    check_register(in, 2, 2, 0x22, 24);
    CHECK(in.size == 32);
}

TEST_CASE("parse_declaration lays out the 48-byte skinned declaration") {
    // Survey §3: v0 FLOAT3, v1 FLOAT1, v2 PBYTE4, v3 FLOAT3, v4 FLOAT2, v5 FLOAT2.
    const std::vector<DWORD> tokens = {0x20000000, 0x40320000, 0x40120001, 0x40440002,
                                       0x40320003, 0x40220004, 0x40220005, 0xFFFFFFFF};
    ShaderInputs in;
    DWORD bad = 0;
    REQUIRE(detail::parse_declaration(tokens, in, bad));
    CHECK(in.count == 6);
    check_register(in, 2, 2, 0x44, 16);   // 12 (FLOAT3) + 4 (FLOAT1)
    check_register(in, 5, 5, 0x22, 40);
    CHECK(in.size == 48);
}

TEST_CASE("parse_declaration honours SKIP and SKIPBYTES") {
    // FLOAT2 at 0, SKIP(2): +8 -> FLOAT1 at 16, SKIPBYTES(3): +3 -> PBYTE4 at 23.
    const std::vector<DWORD> tokens = {0x20000000, 0x40220000, 0x50020000, 0x40120001, 0x58030000, 0x40440002, 0xFFFFFFFF};
    ShaderInputs in;
    DWORD bad = 0;
    REQUIRE(detail::parse_declaration(tokens, in, bad));
    check_register(in, 1, 1, 0x12, 16);
    check_register(in, 2, 2, 0x44, 23);
    CHECK(in.size == 27);
}

TEST_CASE("parse_declaration refuses what xd3d8 cannot read, naming the token") {
    const struct {
        DWORD token;
        const char* what;
    } cases[] = {{0x40400000, "D3DCOLOR (0x40) data type"},
                 {0x40160000, "NORMPACKED3 (0x16) data type"},
                 {0x20000001, "stream 1"},
                 {0x82000000, "D3DVSD_CONST"},
                 {0x60000000, "tessellator token"},
                 {0x40320010, "register v16"}};
    for (const auto& k : cases) {
        CAPTURE(k.what);
        ShaderInputs in;
        DWORD bad = 0;
        CHECK_FALSE(detail::parse_declaration({0x20000000, k.token, 0xFFFFFFFF}, in, bad));
        CHECK(bad == k.token);
    }
}

TEST_CASE("fetch_inputs expands FLOAT1-4 with (0, 0, 1) and PBYTE4 as bytes / 255") {
    // Facts §4 "Inputs missing components"; PBYTE4 is normalised (facts §4, the arl proof).
    const std::vector<DWORD> tokens = {0x20000000, 0x40120000, 0x40220001, 0x40320002, 0x40420003, 0x40440004, 0xFFFFFFFF};
    ShaderInputs in;
    DWORD bad = 0;
    REQUIRE(detail::parse_declaration(tokens, in, bad));
    REQUIRE(in.size == 44);   // 4 + 8 + 12 + 16 + 4
    uint8_t vertex[44];
    const float floats[10] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    std::memcpy(vertex, floats, sizeof floats);
    const uint8_t bytes[4] = {0, 51, 255, 5};
    std::memcpy(vertex + 40, bytes, 4);
    xshader::VertexIn v;
    detail::fetch_inputs(in, vertex, v);
    CHECK(v.v[0][0] == 1.0f); CHECK(v.v[0][1] == 0.0f); CHECK(v.v[0][2] == 0.0f); CHECK(v.v[0][3] == 1.0f);
    CHECK(v.v[1][0] == 2.0f); CHECK(v.v[1][1] == 3.0f); CHECK(v.v[1][2] == 0.0f); CHECK(v.v[1][3] == 1.0f);
    CHECK(v.v[2][0] == 4.0f); CHECK(v.v[2][2] == 6.0f); CHECK(v.v[2][3] == 1.0f);
    CHECK(v.v[3][0] == 7.0f); CHECK(v.v[3][3] == 10.0f);
    CHECK(v.v[4][0] == 0.0f);
    CHECK(v.v[4][1] == 51.0f / 255.0f);
    CHECK(v.v[4][2] == 1.0f);
    CHECK(v.v[4][3] == 5.0f / 255.0f);
    CHECK(v.v[5][3] == 0.0f);   // undeclared registers are left alone
}
