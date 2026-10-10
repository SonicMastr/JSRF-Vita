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

TEST_CASE("FrameQueue retains immutable upload storage across repeated drops without copying pixels") {
    rhi::FrameQueue queue(1);
    rhi::FrameList first;
    first.begin_frame(1);
    std::vector<uint8_t> pixels(256 * 256 * 4, 0x73);
    first.create_texture(7, {rhi::TextureFormat::RGBA8, 256, 256, 1});
    first.update_texture(7, 0, pixels.data(), pixels.size());
    first.present();
    pixels.assign(pixels.size(), 0x42); // The queue owns a snapshot, independent of the caller.
    const uint8_t* uploaded = first.texture_bytes(first.texture_updates()[0]);
    std::weak_ptr<const std::vector<uint8_t>> storage = first.texture_updates()[0].pixels;
    CHECK_FALSE(storage.expired());
    CHECK(first.arena().empty());
    queue.push(std::move(first));
    CHECK(queue.push(frame(2)) == 1);
    CHECK(queue.push(frame(3)) == 1);
    rhi::FrameList out;
    REQUIRE(queue.pop_wait(out, 0));
    REQUIRE(out.texture_updates().size() == 1);
    const uint8_t* retained = out.texture_bytes(out.texture_updates()[0]);
    CHECK(retained == uploaded);
    CHECK(retained[0] == 0x73);
    CHECK(retained[pixels.size() - 1] == 0x73);
    CHECK(out.arena().empty());
    CHECK(rhi::validate(out).empty());
    CHECK(queue.dropped() == 2);
    out = rhi::FrameList{};
    CHECK(storage.expired());
}

TEST_CASE("FrameQueue recycles a dropped arena after retaining its resource snapshots") {
    rhi::FrameQueue queue(1);
    rhi::FrameList first;
    first.begin_frame(1);
    const uint8_t pixels[] = {1, 2, 3, 4};
    first.create_texture(7, {rhi::TextureFormat::RGBA8, 1, 1, 1});
    first.update_texture(7, 0, pixels, sizeof pixels);
    first.allocate(2u << 20);
    first.present();
    const size_t capacity = first.arena().capacity();
    const uint8_t* original_arena = first.arena().data();
    const uint8_t* original_pixels = first.texture_bytes(first.texture_updates()[0]);
    queue.push(std::move(first));
    REQUIRE(queue.push(frame(2)) == 1);
    auto reused = queue.acquire_frame();
    CHECK(reused.arena().empty());
    CHECK(reused.commands().empty());
    CHECK(reused.texture_updates().empty());
    CHECK(reused.frame_number() == 0);
    CHECK(reused.arena().capacity() == capacity);
    const auto bytes = reused.allocate(16);
    CHECK(reused.arena_bytes(bytes) == original_arena);
    rhi::FrameList pending;
    REQUIRE(queue.pop_wait(pending, 0));
    REQUIRE(pending.texture_updates().size() == 1);
    CHECK(pending.texture_bytes(pending.texture_updates()[0]) == original_pixels);
    CHECK(pending.texture_bytes(pending.texture_updates()[0])[3] == 4);
    CHECK(queue.acquire_frame().arena().capacity() == 0);
}

TEST_CASE("FrameQueue recycles completed storage and releases its texture snapshots") {
    rhi::FrameQueue queue(2);
    rhi::FrameList completed;
    completed.begin_frame(1);
    const uint8_t pixel[] = {1, 2, 3, 4};
    completed.update_texture(7, 0, pixel, sizeof pixel);
    completed.allocate(1024);
    const size_t capacity = completed.arena().capacity();
    std::weak_ptr<const std::vector<uint8_t>> snapshot = completed.texture_updates()[0].pixels;
    queue.recycle_frame(std::move(completed));
    CHECK(snapshot.expired());
    rhi::FrameList smaller;
    smaller.allocate(32);
    queue.recycle_frame(std::move(smaller));
    auto reused = queue.acquire_frame();
    CHECK(reused.arena().capacity() == capacity);
    CHECK(reused.arena().empty());
    CHECK(reused.texture_updates().empty());
    CHECK(reused.commands().empty());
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

// Spec M5-D8: a frame listed for probing is never dropped, so a probe (and its golden dHash) lands on exactly that
// frame.
TEST_CASE("FrameQueue keeps a listed frame and drops the oldest frame that is not listed (spec M5-D8)") {
    rhi::FrameQueue q(2);
    q.keep({1});
    q.push(frame(1));
    q.push(frame(2));
    CHECK(q.push(frame(3)) == 1);   // frame 2 goes, not the older frame 1
    CHECK(q.dropped() == 1);
    rhi::FrameList out;
    REQUIRE(q.pop_wait(out, 0));
    CHECK(out.frame_number() == 1);
    REQUIRE(q.pop_wait(out, 0));
    CHECK(out.frame_number() == 3);
    CHECK_FALSE(q.pop_wait(out, 0));
}

TEST_CASE("FrameQueue holds more than its capacity rather than drop a listed frame (spec M5-D8)") {
    rhi::FrameQueue q(1);
    q.keep({4, 5});
    q.push(frame(4));
    CHECK(q.push(frame(5)) == 0);   // both are listed: nothing can go
    CHECK(q.push(frame(6)) == 0);   // the pushed frame is the only unlisted one, and it is newest: it waits its turn
    CHECK(q.push(frame(7)) == 1);   // frame 6 goes
    rhi::FrameList out;
    for (uint64_t want : {4u, 5u, 7u}) {
        REQUIRE(q.pop_wait(out, 0));
        CHECK(out.frame_number() == want);
    }
    CHECK(q.dropped() == 1);
}

TEST_CASE("FrameQueue moves the texture commands of a frame dropped behind a listed one into the frame after it") {
    const uint8_t texels[4] = {1, 2, 3, 4};
    rhi::FrameList with_texture;
    with_texture.begin_frame(2);
    with_texture.create_texture(6, rhi::TextureDesc{rhi::TextureFormat::RGBA8, 1, 1, 1});
    with_texture.update_texture(6, 0, with_texture.append(texels, sizeof texels));
    with_texture.present();
    rhi::FrameQueue q(2);
    q.keep({1});
    q.push(frame(1));
    q.push(std::move(with_texture));
    CHECK(q.push(frame(3)) == 1);
    rhi::FrameList out;
    REQUIRE(q.pop_wait(out, 0));
    CHECK(out.frame_number() == 1);
    CHECK(out.texture_creates().empty());   // the texture is not created before the frame that would have created it
    REQUIRE(q.pop_wait(out, 0));
    CHECK(out.frame_number() == 3);
    REQUIRE(out.texture_creates().size() == 1);
    CHECK(out.texture_creates()[0].id == 6);
}
