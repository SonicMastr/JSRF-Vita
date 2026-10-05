// rhi::FrameQueue: the hand-off from the game's D3D thread to the render thread (spec M3a §4.3 Swap, plan P2).
#include <doctest/doctest.h>
#include <rhi/rhi.h>

#include <chrono>
#include <thread>

namespace {

rhi::FrameList frame(uint64_t n) {
    rhi::FrameList f;
    f.begin_frame(n);
    f.present();
    return f;
}

}  // namespace

TEST_CASE("FrameQueue hands frames over in order") {
    rhi::FrameQueue q(2);
    CHECK(q.push(frame(1)) == 0);
    CHECK(q.push(frame(2)) == 0);
    rhi::FrameList out;
    REQUIRE(q.pop_wait(out, 0));
    CHECK(out.frame_number() == 1);
    REQUIRE(q.pop_wait(out, 0));
    CHECK(out.frame_number() == 2);
    CHECK_FALSE(q.pop_wait(out, 0));
}

TEST_CASE("FrameQueue drops the oldest frame when full, and counts it") {
    rhi::FrameQueue q(2);
    q.push(frame(1));
    q.push(frame(2));
    CHECK(q.push(frame(3)) == 1);
    CHECK(q.dropped() == 1);
    rhi::FrameList out;
    REQUIRE(q.pop_wait(out, 0));
    CHECK(out.frame_number() == 2);   // frame 1 was the one dropped
}

TEST_CASE("FrameQueue::pop_wait wakes when a frame arrives and times out without one") {
    rhi::FrameQueue q(2);
    rhi::FrameList out;
    const auto start = std::chrono::steady_clock::now();
    CHECK_FALSE(q.pop_wait(out, 20'000'000));   // 20 ms
    CHECK(std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(15));

    std::thread producer([&q] {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        q.push(frame(9));
    });
    CHECK(q.pop_wait(out, 2'000'000'000));   // 2 s: far longer than the producer needs
    CHECK(out.frame_number() == 9);
    producer.join();
}

TEST_CASE("FrameQueue moves a dropped frame's texture commands into the next frame (plan ruling R4)") {
    const uint8_t texels[4] = {1, 2, 3, 4};
    rhi::FrameList with_texture;
    with_texture.begin_frame(1);
    with_texture.create_texture(6, rhi::TextureDesc{rhi::TextureFormat::RGBA8, 1, 1, 1});
    with_texture.update_texture(6, 0, with_texture.append(texels, sizeof texels));
    with_texture.present();

    SUBCASE("into the frame that is now oldest") {
        rhi::FrameQueue q(2);
        q.push(std::move(with_texture));
        q.push(frame(2));
        CHECK(q.push(frame(3)) == 1);
        rhi::FrameList out;
        REQUIRE(q.pop_wait(out, 0));
        CHECK(out.frame_number() == 2);
        using C = rhi::Command;
        CHECK(out.commands() == std::vector<C>{C::BeginFrame, C::CreateTexture, C::UpdateTexture, C::Present});
        REQUIRE(out.texture_updates().size() == 1);
        CHECK(out.arena()[out.texture_updates()[0].data.offset + 3] == 4);
    }
    SUBCASE("into the pushed frame when the queue holds one") {
        rhi::FrameQueue q(1);
        q.push(std::move(with_texture));
        CHECK(q.push(frame(2)) == 1);
        rhi::FrameList out;
        REQUIRE(q.pop_wait(out, 0));
        CHECK(out.frame_number() == 2);
        REQUIRE(out.texture_creates().size() == 1);
        CHECK(out.texture_creates()[0].id == 6);
    }
}
