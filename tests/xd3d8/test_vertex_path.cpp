// FVF layouts, the XYZRHW mapping, primitive conversion and the draw-counter line (spec M3b §4.3; facts §1, §2, §6,
// §9; rulings R5, R7).
#include <doctest/doctest.h>

#include <cmath>
#include <vector>

#include "d3d_fixture.h"
#include "draw_stats.h"
#include "vertex_path.h"

using namespace xd3d8;
using rhi::AttribSlot;
using rhi::AttribType;

namespace {

void check_attribute(const rhi::VertexLayout& l, uint8_t i, AttribSlot slot, AttribType type, uint16_t offset) {
    REQUIRE(i < l.count);
    INFO("attribute " << int(i));
    CHECK(l.attributes[i].slot == slot);
    CHECK(l.attributes[i].type == type);
    CHECK(l.attributes[i].offset == offset);
}

}  // namespace

TEST_CASE("fvf_layout of every FVF the game draws with (survey §2, facts §6, §8)") {
    D3dFixture f;   // fvf_layout may warn, which needs a kernel
    rhi::VertexLayout l;
    // 0x1C4 XYZRHW | DIFFUSE | SPECULAR | TEX1: 16 + 4 + 4 + 8 = 32 (logos, warning, Begin/End).
    REQUIRE(detail::fvf_layout(0x1C4, l));
    CHECK(l.stride == 32);
    CHECK(l.count == 4);
    check_attribute(l, 0, AttribSlot::Position, AttribType::Float4, 0);
    check_attribute(l, 1, AttribSlot::Diffuse, AttribType::UByte4Norm, 16);
    check_attribute(l, 2, AttribSlot::Specular, AttribType::UByte4Norm, 20);
    check_attribute(l, 3, AttribSlot::Tex0, AttribType::Float2, 24);
    // 0x202 XYZ | TEX2: 12 + 8 + 8 = 28 (the city).
    REQUIRE(detail::fvf_layout(0x202, l));
    CHECK(l.stride == 28);
    CHECK(l.count == 3);
    check_attribute(l, 0, AttribSlot::Position, AttribType::Float3, 0);
    check_attribute(l, 1, AttribSlot::Tex0, AttribType::Float2, 12);
    check_attribute(l, 2, AttribSlot::Tex1, AttribType::Float2, 20);
    // 0x112 XYZ | NORMAL | TEX1: 12 + 12 + 8 = 32.
    REQUIRE(detail::fvf_layout(0x112, l));
    CHECK(l.stride == 32);
    check_attribute(l, 1, AttribSlot::Normal, AttribType::Float3, 12);
    check_attribute(l, 2, AttribSlot::Tex0, AttribType::Float2, 24);
    // 0x042 XYZ | DIFFUSE = 16; 0x142 adds TEX1 = 24; 0x1C2 XYZ | DIFFUSE | SPECULAR | TEX1 = 28.
    REQUIRE(detail::fvf_layout(0x042, l));
    CHECK(l.stride == 16);
    REQUIRE(detail::fvf_layout(0x142, l));
    CHECK(l.stride == 24);
    REQUIRE(detail::fvf_layout(0x1C2, l));
    CHECK(l.stride == 28);
    check_attribute(l, 3, AttribSlot::Tex0, AttribType::Float2, 20);
    // 0x1118 = XYZB2 (0x008: FLOAT3 + 2 weight floats = 20 bytes) | NORMAL | TEX1, bit 0x1000 ignored:
    // 20 + 12 + 8 = 40, the survey's stride. The weights are not in the layout (VERTEXBLEND stays 0).
    REQUIRE(detail::fvf_layout(0x1118, l));
    CHECK(l.stride == 40);
    CHECK(l.count == 3);
    check_attribute(l, 0, AttribSlot::Position, AttribType::Float3, 0);
    check_attribute(l, 1, AttribSlot::Normal, AttribType::Float3, 20);
    check_attribute(l, 2, AttribSlot::Tex0, AttribType::Float2, 32);
}

TEST_CASE("fvf_layout: texture-coordinate sizes, blend weights and the ignored bits") {
    D3dFixture f;
    rhi::VertexLayout l;
    // TEX1 with size code 3 in bits 16-17: one float (table 0x0019A488 = {2, 3, 4, 1}). 12 + 4 = 16.
    REQUIRE(detail::fvf_layout(0x00030102, l));
    CHECK(l.stride == 16);
    check_attribute(l, 1, AttribSlot::Tex0, AttribType::Float1, 12);
    // TEX2, set 0 code 1 (3 floats), set 1 code 2 (4 floats): bits 16-19 = 0b1001. 12 + 12 + 16 = 40.
    REQUIRE(detail::fvf_layout(0x00090202, l));
    CHECK(l.stride == 40);
    check_attribute(l, 1, AttribSlot::Tex0, AttribType::Float3, 12);
    check_attribute(l, 2, AttribSlot::Tex1, AttribType::Float4, 24);
    // TEX3: the third set goes to Tex2, which stage 2 reads (spec M5-D5). 12 + 3 * 8 = 36.
    REQUIRE(detail::fvf_layout(0x302, l));
    CHECK(l.stride == 36);
    CHECK(l.count == 4);
    check_attribute(l, 3, AttribSlot::Tex2, AttribType::Float2, 28);
    // TEX4: all four sets. 12 + 4 * 8 = 44.
    REQUIRE(detail::fvf_layout(0x402, l));
    CHECK(l.stride == 44);
    CHECK(l.count == 5);
    check_attribute(l, 4, AttribSlot::Tex3, AttribType::Float2, 36);
    // XYZB1 (0x006): 12 + 4; XYZB4 (0x00C): 12 + 16; 0x00E (five weights): 12 + 20.
    REQUIRE(detail::fvf_layout(0x006, l));
    CHECK(l.stride == 16);
    REQUIRE(detail::fvf_layout(0x00C, l));
    CHECK(l.stride == 28);
    REQUIRE(detail::fvf_layout(0x00E, l));
    CHECK(l.stride == 32);
    // The XDK parser (0x0018FA90) never tests 0x1000, 0x020 or 0x001, so they change nothing (facts §6).
    rhi::VertexLayout plain;
    REQUIRE(detail::fvf_layout(0x1C4, plain));
    REQUIRE(detail::fvf_layout(0x1C4 | 0x1000 | 0x020 | 0x001, l));
    CHECK(l == plain);
}

TEST_CASE("fvf_layout refuses an FVF it cannot read, warning once per code") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    rhi::VertexLayout l;
    CHECK_FALSE(detail::fvf_layout(0x040, l));    // DIFFUSE without a position
    CHECK_FALSE(detail::fvf_layout(0x2042, l));   // bit 0x2000: not an FVF bit
    CHECK_FALSE(detail::fvf_layout(0x502, l));    // TEXCOUNT 5: the Xbox has four sets
    CHECK_FALSE(detail::fvf_layout(0x2042, l));
    CHECK(count_log_lines_starting_with("fvf_layout") == 3);
}

TEST_CASE("clip_vertex_layout describes ClipVertex") {
    const rhi::VertexLayout l = detail::clip_vertex_layout();
    CHECK(l.stride == sizeof(detail::ClipVertex));
    CHECK(l.count == 7);
    check_attribute(l, 0, AttribSlot::Position, AttribType::Float4, 0);
    check_attribute(l, 1, AttribSlot::Diffuse, AttribType::Float4, 16);
    check_attribute(l, 2, AttribSlot::Specular, AttribType::Float4, 32);
    check_attribute(l, 3, AttribSlot::Tex0, AttribType::Float4, 48);   // spec M5-D5: four sets of four floats
    check_attribute(l, 4, AttribSlot::Tex1, AttribType::Float4, 64);
    check_attribute(l, 5, AttribSlot::Tex2, AttribType::Float4, 80);
    check_attribute(l, 6, AttribSlot::Tex3, AttribType::Float4, 96);
}

TEST_CASE("xyzrhw_to_clip: window pixels + 0.53125, snapped to 1/16, to clip space, z in [0, 1], w = 1/rhw (R7)") {
    const float d24 = 16777215.0f, d16 = 65535.0f;
    float clip[4];
    // (319.46875, 239.46875) + 0.53125 = (320, 240), the centre: ndc (0, 0). rhw 1: w 1.
    const float centre[4] = {319.46875f, 239.46875f, 0.25f, 1.0f};
    detail::xyzrhw_to_clip(centre, 640, 480, d24, clip);
    CHECK(clip[0] == doctest::Approx(0.0f));
    CHECK(clip[1] == doctest::Approx(0.0f));
    CHECK(clip[2] == doctest::Approx(0.25f));
    CHECK(clip[3] == 1.0f);
    // (639.46875, 479.46875) lands on the bottom-right corner: ndc (1, -1).
    const float corner[4] = {639.46875f, 479.46875f, 1.0f, 1.0f};
    detail::xyzrhw_to_clip(corner, 640, 480, d24, clip);
    CHECK(clip[0] == doctest::Approx(1.0f));
    CHECK(clip[1] == doctest::Approx(-1.0f));
    CHECK(clip[2] == doctest::Approx(1.0f));
    // (0, 0), z 0.5, rhw 0.5: w = 2. x_hw = y_hw = 0.53125, snapped to 1/16: trunc(8.5) / 16 = 0.5, the pixel centre
    // (facts §2). ndc.x = 2 * 0.5 / 640 - 1 = -0.9984375, ndc.y = 1 - 2 * 0.5 / 480 = 0.997916666667;
    // clip = ndc * 2, depth 0.5 * 2 = 1.
    const float origin[4] = {0.0f, 0.0f, 0.5f, 0.5f};
    detail::xyzrhw_to_clip(origin, 640, 480, d24, clip);
    CHECK(clip[0] == doctest::Approx(-1.996875));
    CHECK(clip[1] == doctest::Approx(1.995833333333));
    CHECK(clip[2] == doctest::Approx(1.0f));
    CHECK(clip[3] == 2.0f);
    // The depth does not depend on the depth format: z_hw / zscale = z (facts §1).
    detail::xyzrhw_to_clip(origin, 640, 480, d16, clip);
    CHECK(clip[2] == doctest::Approx(1.0f));
    // rhw 0: w = +inf, clamped to 2^64; rhw -1e30: w = -1e-30, clamped to -2^-64 (xemu clampAwayZeroInf).
    const float flat[4] = {10.0f, 10.0f, 0.5f, 0.0f};
    detail::xyzrhw_to_clip(flat, 640, 480, d24, clip);
    CHECK(clip[3] == std::ldexp(1.0f, 64));
    const float behind[4] = {10.0f, 10.0f, 0.5f, -1e30f};
    detail::xyzrhw_to_clip(behind, 640, 480, d24, clip);
    CHECK(clip[3] == -std::ldexp(1.0f, -64));
}

TEST_CASE("hw_to_clip divides z by the depth scale and keeps w") {
    // Hardware coordinates as the vertex-program fix-up leaves them (facts §2): (320, 240) is the centre.
    const float hw[4] = {320.0f, 240.0f, 8388607.5f, 4.0f};
    float clip[4];
    detail::hw_to_clip(hw, 640, 480, 16777215.0f, clip);
    CHECK(clip[0] == doctest::Approx(0.0f));
    CHECK(clip[1] == doctest::Approx(0.0f));
    CHECK(clip[2] == doctest::Approx(2.0f));   // 8388607.5 / 16777215 = 0.5, times w = 4
    CHECK(clip[3] == 4.0f);
}

TEST_CASE("hw_to_clip clamps w away from zero by its sign, so -0 becomes -2^-64 (facts §4, xemu clampAwayZeroInf)") {
    const float hw[4] = {320.0f, 240.0f, 0.0f, -0.0f};
    float clip[4];
    detail::hw_to_clip(hw, 640, 480, 16777215.0f, clip);
    CHECK(clip[3] == -std::ldexp(1.0f, -64));
    const float positive_zero[4] = {320.0f, 240.0f, 0.0f, 0.0f};
    detail::hw_to_clip(positive_zero, 640, 480, 16777215.0f, clip);
    CHECK(clip[3] == std::ldexp(1.0f, -64));
}

TEST_CASE("hw_to_clip truncates x and y to 1/16 pixel, z untouched (xemu roundScreenCoords; facts §2)") {
    // x 320.09 -> trunc(5121.44) / 16 = 320.0625; y 240.03 -> trunc(3840.48) / 16 = 240.
    // ndc.x = 2 * 320.0625 / 640 - 1 = 0.0001953125; ndc.y = 1 - 2 * 240 / 480 = 0.
    const float hw[4] = {320.09f, 240.03f, 0.0f, 1.0f};
    float clip[4];
    detail::hw_to_clip(hw, 640, 480, 16777215.0f, clip);
    CHECK(clip[0] == doctest::Approx(0.0001953125).epsilon(1e-6));
    CHECK(clip[1] == doctest::Approx(0.0f));
    CHECK(clip[2] == 0.0f);
    // Truncation goes toward zero: -0.09 -> trunc(-1.44) / 16 = -0.0625. ndc.x = 2 * -0.0625 / 640 - 1.
    const float left[4] = {-0.09f, 0.0f, 0.0f, 1.0f};
    detail::hw_to_clip(left, 640, 480, 16777215.0f, clip);
    CHECK(clip[0] == doctest::Approx(-1.0001953125));
}

TEST_CASE("depth_scale follows the depth surface's format (facts §1: FUN_00192D90)") {
    D3dFixture f;
    create_jsrf_device();   // LIN_D24S8 (0x2E)
    CHECK(detail::depth_scale(detail::device()) == 16777215.0f);
}

TEST_CASE("depth_scale has an entry for every depth format code (facts §1 table)") {
    D3dFixture f;
    create_jsrf_device();
    detail::Device& d = detail::device();
    REQUIRE(d.depth_target != nullptr);
    const DWORD low_bits = d.depth_target->Format & 0xFF;   // only the format code (bits 8-15) matters
    struct {
        DWORD code;
        float scale;
    } cases[] = {{0x2A, 16777215.0f},    // D24S8      0x4B7FFFFF
                 {0x2E, 16777215.0f},    // LIN_D24S8  0x4B7FFFFF
                 {0x2C, 65535.0f},       // D16        0x477FFF00
                 {0x30, 65535.0f},       // LIN_D16    0x477FFF00
                 {0x2B, 1.0e30f},        // F24S8      0x7149F2CA
                 {0x2F, 1.0e30f},        // LIN_F24S8  0x7149F2CA
                 {0x2D, 511.9375f},      // F16        0x43FFF800 (1.99975586 x 2^8)
                 {0x31, 511.9375f}};     // LIN_F16    0x43FFF800
    for (const auto& k : cases) {
        CAPTURE(k.code);
        d.depth_target->Format = (k.code << 8) | low_bits;
        CHECK(detail::depth_scale(d) == k.scale);
    }
}

TEST_CASE("convert_primitive: Xbox D3DPT 1-10 (facts §9)") {
    rhi::Prim p;
    CHECK(detail::convert_primitive(1, p) == detail::PrimConversion::Direct);
    CHECK(p == rhi::Prim::PointList);
    CHECK(detail::convert_primitive(2, p) == detail::PrimConversion::Direct);
    CHECK(p == rhi::Prim::LineList);
    CHECK(detail::convert_primitive(4, p) == detail::PrimConversion::Direct);
    CHECK(p == rhi::Prim::LineStrip);
    CHECK(detail::convert_primitive(5, p) == detail::PrimConversion::Direct);
    CHECK(p == rhi::Prim::TriangleList);
    CHECK(detail::convert_primitive(6, p) == detail::PrimConversion::Direct);
    CHECK(p == rhi::Prim::TriangleStrip);
    CHECK(detail::convert_primitive(7, p) == detail::PrimConversion::FanToTriangles);
    CHECK(p == rhi::Prim::TriangleList);
    CHECK(detail::convert_primitive(8, p) == detail::PrimConversion::QuadListToTriangles);
    CHECK(p == rhi::Prim::TriangleList);
    CHECK(detail::convert_primitive(3, p) == detail::PrimConversion::LineLoopToStrip);
    CHECK(p == rhi::Prim::LineStrip);
    CHECK(detail::convert_primitive(9, p) == detail::PrimConversion::QuadStripToTriangles);
    CHECK(p == rhi::Prim::TriangleList);
    CHECK(detail::convert_primitive(10, p) == detail::PrimConversion::FanToTriangles);
    CHECK(p == rhi::Prim::TriangleList);
    CHECK(detail::convert_primitive(0, p) == detail::PrimConversion::Unsupported);
}

TEST_CASE("quad lists and fans become triangle lists with the same winding") {
    std::vector<uint16_t> out;
    // Quad (a, b, c, d) -> (a, b, c), (a, c, d); a trailing partial quad is dropped.
    detail::quad_list_indices(10, out);
    CHECK(out == std::vector<uint16_t>{0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7});
    // Fan of 5 -> (0, 1, 2), (0, 2, 3), (0, 3, 4).
    detail::fan_indices(5, out);
    CHECK(out == std::vector<uint16_t>{0, 1, 2, 0, 2, 3, 0, 3, 4});
    detail::fan_indices(2, out);
    CHECK(out.empty());
}

TEST_CASE("converted primitive patterns retain full U16 vertex addresses") {
    using detail::PrimConversion;
    std::vector<uint16_t> out;
    detail::converted_indices(PrimConversion::LineLoopToStrip, 65536, out);
    REQUIRE(out.size() == 65537);
    CHECK(out[65535] == 65535);
    CHECK(out.back() == 0);
    detail::converted_indices(PrimConversion::QuadStripToTriangles, 65536, out);
    REQUIRE(out.size() == 32767 * 6);
    CHECK(out[out.size() - 4] == 65535);
    CHECK(out.back() == 65534);
    const uint16_t source[] = {65535, 65533, 65534};
    detail::converted_indices(PrimConversion::FanToTriangles, 3, out, source, 65533);
    CHECK(out == std::vector<uint16_t>{2, 0, 1});
    for (const auto conversion : {PrimConversion::LineLoopToStrip, PrimConversion::QuadStripToTriangles,
                                 PrimConversion::FanToTriangles}) {
        detail::converted_indices(conversion, 0, out);
        CHECK(out.empty());
    }
}

TEST_CASE("converted fan and quad lists map long indexed inputs before narrowing") {
    using detail::PrimConversion;
    std::vector<uint16_t> source(65540, 0), out;
    for (size_t i = 65536; i < source.size(); ++i) source[i] = 1;
    detail::converted_indices(PrimConversion::QuadListToTriangles, uint32_t(source.size()), out, source.data());
    REQUIRE(out.size() == source.size() / 4 * 6);
    for (size_t i = out.size() - 6; i < out.size(); ++i) CHECK(out[i] == 1);
    detail::converted_indices(PrimConversion::FanToTriangles, uint32_t(source.size()), out, source.data());
    REQUIRE(out.size() == (source.size() - 2) * 3);
    CHECK(out[out.size() - 3] == 0);
    CHECK(out[out.size() - 2] == 1);
    CHECK(out.back() == 1);
}

TEST_CASE("drawable_count drops a trailing partial primitive") {
    CHECK(detail::drawable_count(rhi::Prim::TriangleList, 7) == 6);
    CHECK(detail::drawable_count(rhi::Prim::TriangleList, 2) == 0);
    CHECK(detail::drawable_count(rhi::Prim::TriangleStrip, 2) == 0);
    CHECK(detail::drawable_count(rhi::Prim::TriangleStrip, 4) == 4);
    CHECK(detail::drawable_count(rhi::Prim::LineList, 5) == 4);
    CHECK(detail::drawable_count(rhi::Prim::LineStrip, 1) == 0);
    CHECK(detail::drawable_count(rhi::Prim::PointList, 1) == 1);
}

TEST_CASE("format_draw_stats lists only the nonzero reasons, in enum order") {
    detail::DrawStats s;
    CHECK(detail::format_draw_stats(s) == "d3d: draws 0 executed, 0 skipped (none)");
    s.executed = 563;
    s.skipped[size_t(detail::SkipReason::Range)] = 2;
    s.skipped[size_t(detail::SkipReason::Prim)] = 1;
    CHECK(detail::format_draw_stats(s) == "d3d: draws 563 executed, 3 skipped (prim: 1, range: 2)");
    s.skipped[size_t(detail::SkipReason::State)] = 4;
    s.skipped[size_t(detail::SkipReason::Fvf)] = 5;
    s.skipped[size_t(detail::SkipReason::Vsh)] = 6;
    s.skipped[size_t(detail::SkipReason::Decl)] = 7;
    CHECK(detail::format_draw_stats(s) ==
          "d3d: draws 563 executed, 25 skipped (state: 4, fvf: 5, prim: 1, vsh: 6, decl: 7, range: 2)");
}
