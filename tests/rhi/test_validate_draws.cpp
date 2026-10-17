// validate() for the M3b commands (spec M3b §4.2): texture commands, clears and draws.
#include <doctest/doctest.h>
#include <rhi/rhi.h>

#include "rhi_test_helpers.h"

namespace {

// BeginFrame and BeginPass; the caller records, then finish() closes the pass and presents.
rhi::FrameList open_frame() {
    rhi::FrameList f;
    f.begin_frame(1);
    f.begin_pass(rhi::Target::Backbuffer, {});
    return f;
}

void finish(rhi::FrameList& f) {
    f.end_pass();
    f.present();
}

// validate()'s message for a frame holding one draw that `edit` changes from a valid full-screen triangle.
template <typename Edit>
std::string draw_error(Edit edit) {
    rhi::FrameList f = open_frame();
    rhi::DrawCall d = rhi_test::color_draw(f, rhi_test::full_screen_triangle(1, 0, 0, 1));
    edit(f, d);
    f.draw(d);
    finish(f);
    return rhi::validate(f);
}

}  // namespace

TEST_CASE("validate accepts a draw and a clear inside a pass") {
    CHECK(draw_error([](rhi::FrameList&, rhi::DrawCall&) {}) == "");
    rhi::FrameList f = open_frame();
    f.clear(rhi::ClearOp{});
    finish(f);
    CHECK(rhi::validate(f) == "");
}

TEST_CASE("validate refuses clears and draws outside a pass") {
    rhi::FrameList clear_outside;
    clear_outside.begin_frame(1);
    clear_outside.clear(rhi::ClearOp{});
    clear_outside.present();
    CHECK(rhi::validate(clear_outside) == "Clear outside a pass");

    rhi::FrameList draw_outside;
    draw_outside.begin_frame(1);
    draw_outside.draw(rhi_test::color_draw(draw_outside, rhi_test::full_screen_triangle(1, 0, 0, 1)));
    draw_outside.present();
    CHECK(rhi::validate(draw_outside) == "Draw outside a pass");
}

TEST_CASE("validate checks texture commands within the frame") {
    const uint8_t texels[16] = {};
    SUBCASE("id 0") {
        rhi::FrameList f = open_frame();
        f.create_texture(0, rhi::TextureDesc{rhi::TextureFormat::RGBA8, 2, 2, 1});
        finish(f);
        CHECK(rhi::validate(f) == "CreateTexture of texture id 0");
    }
    SUBCASE("empty size") {
        rhi::FrameList f = open_frame();
        f.create_texture(4, rhi::TextureDesc{rhi::TextureFormat::BC1, 0, 8, 1});
        finish(f);
        CHECK(rhi::validate(f) == "CreateTexture of texture 4 with an empty size");
    }
    SUBCASE("update without data") {
        rhi::FrameList f = open_frame();
        f.update_texture(4, 0, rhi::ArenaRange{});
        finish(f);
        CHECK(rhi::validate(f) == "UpdateTexture without data");
    }
    SUBCASE("update outside the arena") {
        rhi::FrameList f = open_frame();
        f.append(texels, sizeof texels);
        f.update_texture(4, 0, rhi::ArenaRange{8, 16});   // bytes 8..24 of a 16-byte arena
        finish(f);
        CHECK(rhi::validate(f) == "UpdateTexture data outside the arena");
    }
    SUBCASE("destroy id 0") {
        rhi::FrameList f = open_frame();
        f.destroy_texture(0);
        finish(f);
        CHECK(rhi::validate(f) == "DestroyTexture of texture id 0");
    }
    SUBCASE("texture commands are allowed inside and outside a pass") {
        rhi::FrameList f;
        f.begin_frame(1);
        f.create_texture(4, rhi::TextureDesc{rhi::TextureFormat::RGBA8, 2, 2, 1});
        f.begin_pass(rhi::Target::Backbuffer, {});
        f.update_texture(4, 0, f.append(texels, sizeof texels));
        f.end_pass();
        f.destroy_texture(4);
        f.present();
        CHECK(rhi::validate(f) == "");
    }
}

TEST_CASE("validate checks a draw's layout") {
    CHECK(draw_error([](rhi::FrameList&, rhi::DrawCall& d) { d.layout.stride = 0; }) ==
          "Draw with a zero vertex stride");
    CHECK(draw_error([](rhi::FrameList&, rhi::DrawCall& d) { d.layout.count = 9; }) ==
          "Draw layout with more than 8 attributes");
    // A float4 at offset 20 ends at byte 36, past the 32-byte stride.
    CHECK(draw_error([](rhi::FrameList&, rhi::DrawCall& d) { d.layout.attributes[1].offset = 20; }) ==
          "Draw layout attribute past the vertex stride");
    CHECK(draw_error([](rhi::FrameList&, rhi::DrawCall& d) {
              d.layout.attributes[1].slot = rhi::AttribSlot::Position;
          }) == "Draw layout names an attribute slot twice");
}

TEST_CASE("validate checks a draw's ranges and counts") {
    CHECK(draw_error([](rhi::FrameList&, rhi::DrawCall& d) { d.vertices.size = 0; }) == "Draw without vertices");
    CHECK(draw_error([](rhi::FrameList&, rhi::DrawCall& d) { d.vertices.offset = 4; }) ==
          "Draw vertices outside the arena");   // 4 + 96 bytes in a 96-byte arena
    CHECK(draw_error([](rhi::FrameList&, rhi::DrawCall& d) { d.count = 2; }) == "Draw count 2 does not fit its primitive");
    CHECK(draw_error([](rhi::FrameList&, rhi::DrawCall& d) { d.first = 1; }) == "Draw reads past its vertices");
    CHECK(draw_error([](rhi::FrameList&, rhi::DrawCall& d) {
              d.prim = rhi::Prim::TriangleStrip;   // 3 is enough for a strip
          }) == "");
    CHECK(draw_error([](rhi::FrameList&, rhi::DrawCall& d) {
              d.prim = rhi::Prim::LineList;   // 3 vertices are not whole segments
          }) == "Draw count 3 does not fit its primitive");
    CHECK(draw_error([](rhi::FrameList&, rhi::DrawCall& d) {
              d.prim = rhi::Prim::PointList;
              d.count = 1;
          }) == "");
}

TEST_CASE("validate checks indexed draws") {
    const uint16_t good[6] = {0, 1, 2, 2, 1, 0};
    CHECK(draw_error([&](rhi::FrameList& f, rhi::DrawCall& d) {
              d.indices = f.append(good, sizeof good);
              d.count = 6;
          }) == "");
    CHECK(draw_error([&](rhi::FrameList& f, rhi::DrawCall& d) {
              d.indices = f.append(good, sizeof good);
              d.first = 3;
              d.count = 6;   // indices 3..8 of 6
          }) == "Draw reads past its indices");
    CHECK(draw_error([&](rhi::FrameList& f, rhi::DrawCall& d) {
              d.indices = f.append(good, sizeof good);
              d.indices.size = 5;
          }) == "Draw indices are not whole 16-bit values");
    const uint16_t past[3] = {0, 1, 3};   // the draw has 3 vertices: 0, 1 and 2
    CHECK(draw_error([&](rhi::FrameList& f, rhi::DrawCall& d) { d.indices = f.append(past, sizeof past); }) ==
          "Draw index past its vertices");
}

TEST_CASE("validate checks only the selected index subrange and preserves range error precedence") {
    const uint16_t indices[12] = {65535, 0, 1, 2, 0, 1, 2, 0, 1, 2, 65535, 65535};
    CHECK(draw_error([&](rhi::FrameList& f, rhi::DrawCall& d) {
        d.indices = f.append(indices, sizeof indices);
        d.first = 1;
        d.count = 9; // Starts two bytes past the arena range; bad prefix/suffix are unused.
    }).empty());
    CHECK(draw_error([&](rhi::FrameList& f, rhi::DrawCall& d) {
        d.indices = f.append(indices, sizeof indices);
        d.first = 1;
        d.count = 12;
    }) == "Draw reads past its indices");
    CHECK(draw_error([&](rhi::FrameList& f, rhi::DrawCall& d) {
        d.indices = f.append(indices, sizeof indices);
        d.indices.size = 23;
        d.count = 12;
    }) == "Draw indices are not whole 16-bit values");
}

TEST_CASE("validate wants a texture in every stage the program reads") {
    // color_draw's stage 0 selects DIFFUSE; make it MODULATE(TEXTURE, CURRENT).
    CHECK(draw_error([](rhi::FrameList&, rhi::DrawCall& d) {
              d.program.stages[0].color_op = rhi::StageOp::Modulate;
              d.program.stages[0].color_arg1 = rhi::StageArg::Texture;
          }) == "Draw stage 0 reads a texture but binds none");
    CHECK(draw_error([](rhi::FrameList&, rhi::DrawCall& d) {
              d.program.stages[0].color_op = rhi::StageOp::Modulate;
              d.program.stages[0].color_arg1 = rhi::StageArg::Texture;
              d.textures[0].texture = 12;
          }) == "");
    // Stage 1 reads its texture only while stage 0 runs.
    CHECK(draw_error([](rhi::FrameList&, rhi::DrawCall& d) {
              d.program.stages[1].color_op = rhi::StageOp::BlendTextureAlpha;
          }) == "Draw stage 1 reads a texture but binds none");
    CHECK(draw_error([](rhi::FrameList&, rhi::DrawCall& d) {
              d.program.stages[0].color_op = rhi::StageOp::Disable;
              d.program.stages[1].color_op = rhi::StageOp::BlendTextureAlpha;
          }) == "");
}

TEST_CASE("validate wants a texture in every stage a combiner program samples (spec M5-D1)") {
    // combiner_textures names the stages that sample; stage 3 sampling with nothing bound is an error.
    CHECK(draw_error([](rhi::FrameList&, rhi::DrawCall& d) {
              d.program.combiners = true;
              d.program.combiner_textures = 0x9;   // stages 0 and 3
              d.textures[0].texture = 12;
          }) == "Draw stage 3 reads a texture but binds none");
    CHECK(draw_error([](rhi::FrameList&, rhi::DrawCall& d) {
              d.program.combiners = true;
              d.program.combiner_textures = 0x9;
              d.textures[0].texture = 12;
              d.textures[3].texture = 13;
          }) == "");
    // In combiner mode the fixed-function stages do not count: this stage 0 would read a texture, but is ignored.
    CHECK(draw_error([](rhi::FrameList&, rhi::DrawCall& d) {
              d.program.combiners = true;
              d.program.stages[0].color_op = rhi::StageOp::Modulate;
              d.program.stages[0].color_arg1 = rhi::StageArg::Texture;
          }) == "");
}
