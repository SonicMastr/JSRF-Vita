// The frame being recorded between Swaps (spec M3b §4.3 Clears, §4.6).
#include <doctest/doctest.h>

#include "d3d_fixture.h"
#include "frame_builder.h"

using namespace xd3d8;

TEST_CASE("frame reservation does not repeat a one-time texture upload") {
    D3dFixture fixture;
    create_jsrf_device();
    auto& recording = detail::frame();
    const std::vector<uint8_t> pixels(256 * 256 * 4, 0x73);
    recording.create_texture(7, {rhi::TextureFormat::RGBA8, 256, 256, 1});
    recording.update_texture(7, 0, recording.append(pixels.data(), pixels.size()));
    size_t expected_draw_bytes = 0;
    SUBCASE("texture-only frame") {}
    SUBCASE("draws after texture bytes keep their data and alignment") {
        const uint8_t vertices[] = {1, 2, 3, 4, 5, 6, 7};
        const uint8_t indices[] = {8, 9, 10, 11, 12, 13};
        rhi::DrawCall draw{};
        draw.vertices = recording.append(vertices, sizeof vertices);
        draw.indices = recording.append(indices, sizeof indices);
        recording.draw(draw);
        expected_draw_bytes = 16; // Each draw range has room for its 4-byte arena alignment.
    }
    auto finished = detail::finish_frame();
    REQUIRE(finished.texture_updates().size() == 1);
    const auto upload = finished.texture_updates()[0].data;
    CHECK(upload.size == pixels.size());
    CHECK(finished.arena()[upload.offset] == 0x73);
    CHECK(finished.arena()[upload.offset + upload.size - 1] == 0x73);
    if (!finished.draws().empty()) {
        const auto& draw = finished.draws()[0];
        CHECK(finished.arena()[draw.vertices.offset + 6] == 7);
        CHECK(finished.arena()[draw.indices.offset + 5] == 13);
    }
    const auto& next = detail::frame();
    CHECK(next.arena().empty());
    CHECK(next.arena().capacity() >= expected_draw_bytes);
    CHECK(next.arena().capacity() <= expected_draw_bytes + (expected_draw_bytes ? 4 : 0));
    CHECK(next.texture_updates().empty());
}

TEST_CASE("frame reservations fit small recurring draw growth without a replacement arena") {
    D3dFixture fixture;
    create_jsrf_device();
    auto& recording = detail::frame();
    constexpr size_t previous_bytes = 7u << 20;
    rhi::DrawCall draw{};
    draw.vertices = recording.allocate(previous_bytes);
    recording.draw(draw);
    auto finished = detail::finish_frame(); // Keep the preceding arena live while recording the next one.
    auto& next = detail::frame();
    const size_t reserved = next.arena().capacity();
    const auto growth = next.allocate(previous_bytes + 1792);
    CHECK(growth.size == previous_bytes + 1792);
    CHECK(next.arena().capacity() == reserved);
    CHECK(next.arena().capacity() <= (8u << 20));
    CHECK(finished.arena().size() == previous_bytes);
}

TEST_CASE("frame start acquires storage from frames dropped at Swap") {
    D3dFixture fixture;
    create_jsrf_device();
    for (unsigned i = 0; i < 3; ++i) {
        detail::frame().allocate(2u << 20);
        D3DDevice_Swap(0);
    }
    const auto& next = detail::frame();
    CHECK(fixture.frames.dropped() == 1);
    CHECK(next.frame_number() == 4);
    CHECK(next.arena().empty());
    CHECK(next.arena().capacity() >= (2u << 20));
    CHECK(next.texture_updates().empty());
}

TEST_CASE("title draw reservations fit one eight-MiB bucket") {
    D3dFixture fixture;
    create_jsrf_device();
    auto& recording = detail::frame();
    rhi::DrawCall draw{};
    draw.vertices = recording.allocate(8241972); // Later title payload, M15 device memory note.
    recording.draw(draw);
    auto finished = detail::finish_frame();
    const auto& next = detail::frame();
    CHECK(next.arena().capacity() == (8u << 20));
    CHECK(finished.arena().size() == 8241972);
}

TEST_CASE("frame start reuses storage completed after the preceding Swap") {
    D3dFixture fixture;
    create_jsrf_device();
    auto& recording = detail::frame();
    rhi::DrawCall draw{};
    draw.vertices = recording.allocate(2u << 20);
    recording.draw(draw);
    const size_t capacity = recording.arena().capacity();
    const auto* bytes = recording.arena().data();
    D3DDevice_Swap(0);
    rhi::FrameList completed;
    REQUIRE(fixture.frames.pop_wait(completed, 0));
    fixture.frames.recycle_frame(std::move(completed));
    // Rendering can finish during guest work between Swap and the next Clear.
    auto& next = detail::frame();
    CHECK(next.arena().capacity() == capacity);
    CHECK(next.arena().data() == bytes);
    CHECK(next.arena().empty());
    CHECK(next.frame_number() == 2);
}

TEST_CASE("frame() begins frame n+1 lazily: BeginFrame and one back-buffer pass that clears nothing") {
    D3dFixture f;
    create_jsrf_device();
    rhi::FrameList& frame = detail::frame();
    CHECK(frame.frame_number() == 1);
    REQUIRE(frame.commands().size() == 2);
    CHECK(frame.commands()[0] == rhi::Command::BeginFrame);
    CHECK(frame.commands()[1] == rhi::Command::BeginPass);
    CHECK(frame.pass_target(0) == rhi::Target::Backbuffer);
    CHECK_FALSE(frame.pass_clear(0).color);
    CHECK_FALSE(frame.pass_clear(0).depth);
    CHECK_FALSE(frame.pass_clear(0).stencil);
    CHECK(&detail::frame() == &frame);                 // the same list until Swap
    CHECK(detail::frame().commands().size() == 2);     // and nothing added by asking again
}

TEST_CASE("each Clear is a clear command inside the pass, the mid-frame Z + stencil clear included") {
    D3dFixture f;
    create_jsrf_device();
    // A title frame (survey §1, §2.2): Clear(0xF3) at the start, Clear(0x03) before the title-logo overlay.
    D3DDevice_Clear(0, nullptr, 0xF3, 0xFF000000, 1.0f, 0);
    D3DDevice_Clear(0, nullptr, 0x03, 0, 1.0f, 0);
    D3DDevice_Swap(0);
    rhi::FrameList frame;
    REQUIRE(f.frames.pop_wait(frame, 0));
    CHECK(rhi::validate(frame).empty());
    const std::vector<rhi::Command> expected = {rhi::Command::BeginFrame, rhi::Command::BeginPass, rhi::Command::Clear,
                                                rhi::Command::Clear, rhi::Command::EndPass, rhi::Command::Present};
    CHECK(frame.commands() == expected);
    REQUIRE(frame.clears().size() == 2);
    const rhi::ClearOp& first = frame.clears()[0];
    CHECK(first.color);
    CHECK(first.rgba[0] == 0.0f);
    CHECK(first.rgba[3] == 1.0f);
    CHECK(first.depth);
    CHECK(first.z == 1.0f);
    CHECK(first.stencil);
    CHECK(first.s == 0);
    const rhi::ClearOp& second = frame.clears()[1];
    CHECK_FALSE(second.color);
    CHECK(second.depth);
    CHECK(second.stencil);
}

TEST_CASE("Swap presents the frame; the next command begins the next frame") {
    D3dFixture f;
    create_jsrf_device();
    D3DDevice_Swap(0);                                   // nothing recorded: still a presented frame
    D3DDevice_Clear(0, nullptr, 0xF0, 0xFFFFFFFF, 1.0f, 0);
    CHECK(detail::frame().frame_number() == 2);
    D3DDevice_Swap(0);
    rhi::FrameList one, two;
    REQUIRE(f.frames.pop_wait(one, 0));
    REQUIRE(f.frames.pop_wait(two, 0));
    CHECK(rhi::validate(one).empty());
    CHECK(rhi::validate(two).empty());
    CHECK(one.frame_number() == 1);
    CHECK(one.clears().empty());
    CHECK(two.frame_number() == 2);
    REQUIRE(two.clears().size() == 1);
    CHECK(two.clears()[0].rgba[0] == 1.0f);
}

TEST_CASE("a Clear of a render target other than the back buffer is recorded in that target's pass (spec M8-D3)") {
    D3dFixture f;
    create_jsrf_device();
    D3DSurface* image = nullptr;
    REQUIRE(D3DDevice_CreateImageSurface(64, 64, 0x12, out(image)) == kS_OK);
    REQUIRE(D3DDevice_SetRenderTarget(gp(image), nullptr) == kS_OK);
    D3DDevice_Clear(0, nullptr, 0xF0, 0, 1.0f, 0);
    CHECK(detail::frame().pass_count() == 1);   // the frame began on the image's target
    CHECK(detail::frame().pass_target(0) != rhi::Target::Backbuffer);
    CHECK(detail::frame().clears().size() == 1);
    D3DSurface* back = nullptr;
    D3DDevice_GetBackBuffer(0, 0, out(back));
    D3DDevice_SetRenderTarget(gp(back), nullptr);
    D3DResource_Release(resource(back));
    D3DResource_Release(resource(image));
}

// Spec M18-D4.1: the front decides when a frame opens and which target each pass draws to, and sends the frame and
// texture packets; the back makes today's FrameList calls in today's order. A frame that opens at CreateTexture, clears,
// moves to an off-screen target and back, and presents, has exactly today's command sequence.
TEST_CASE("M18-D4.1: the frame packets record today's command sequence, frame by frame") {
    D3dFixture f;
    create_jsrf_device();
    D3DTexture* tex = nullptr;
    REQUIRE(D3DDevice_CreateTexture(64, 64, 1, 0, 0x0C, 0, out(tex)) == kS_OK);   // opens frame 1, creates the texture
    D3DDevice_Clear(0, nullptr, 0xF0, 0, 1.0f, 0);
    D3DSurface* image = nullptr;
    REQUIRE(D3DDevice_CreateImageSurface(32, 32, 0x12, out(image)) == kS_OK);
    REQUIRE(D3DDevice_SetRenderTarget(gp(image), nullptr) == kS_OK);   // a colour target, a pass on it
    D3DSurface* back = nullptr;
    D3DDevice_GetBackBuffer(0, 0, out(back));
    REQUIRE(D3DDevice_SetRenderTarget(gp(back), nullptr) == kS_OK);    // back to the back buffer's pass
    D3DDevice_Swap(0);
    D3DDevice_Swap(0);                                                // frame 2: nothing recorded, still presented
    rhi::FrameList one, two;
    REQUIRE(f.frames.pop_wait(one, 0));
    REQUIRE(f.frames.pop_wait(two, 0));
    using C = rhi::Command;
    const std::vector<C> expected_one = {C::BeginFrame, C::BeginPass, C::CreateTexture, C::Clear, C::CreateTexture,
                                         C::EndPass, C::BeginPass, C::EndPass, C::BeginPass, C::EndPass, C::Present};
    CHECK(one.commands() == expected_one);
    CHECK(one.frame_number() == 1);
    REQUIRE(one.pass_count() == 3);
    CHECK(one.pass_target(0) == rhi::Target::Backbuffer);
    CHECK(one.pass_target(1) != rhi::Target::Backbuffer);
    CHECK(one.pass_target(2) == rhi::Target::Backbuffer);
    CHECK(rhi::validate(one).empty());
    const std::vector<C> expected_two = {C::BeginFrame, C::BeginPass, C::EndPass, C::Present};
    CHECK(two.commands() == expected_two);
    CHECK(two.frame_number() == 2);
    D3DResource_Release(resource(back));
    D3DResource_Release(resource(image));
    D3DResource_Release(resource(tex));
}
