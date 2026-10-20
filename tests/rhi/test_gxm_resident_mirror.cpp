// The resident mirror (gxm/m17/resident_mirror.h, spec M18-D4.13): quiet guest vertex runs copied once into
// GPU-friendly memory and drawn from there until a write moves the resident epoch.
#include <doctest/doctest.h>

#include "gxm/m17/resident_mirror.h"

#include <cstring>
#include <vector>

namespace {

using rhi::gxm::m17::ResidentMirror;

std::vector<uint8_t> bytes_of(size_t n, uint8_t seed) {
    std::vector<uint8_t> v(n);
    for (size_t i = 0; i < n; ++i) v[i] = uint8_t(seed + i);
    return v;
}

}  // namespace

TEST_CASE("Resident mirror: a run is copied once and drawn from the copy until the epoch moves") {
    std::vector<uint8_t> pool(4096);
    ResidentMirror mirror;
    mirror.attach(pool.data(), pool.size());
    const std::vector<uint8_t> run = bytes_of(100, 7);

    const uint8_t* first = mirror.place(run.data(), run.size(), 1, true);
    REQUIRE(first != nullptr);
    CHECK(first >= pool.data());
    CHECK(first + run.size() <= pool.data() + pool.size());
    CHECK(std::memcmp(first, run.data(), run.size()) == 0);
    CHECK(mirror.stats().copies == 1);
    CHECK(mirror.stats().copied_bytes == 100);
    // The same run again, in the same or a later frame: the copy, not a second one.
    CHECK(mirror.place(run.data(), run.size(), 1, true) == first);
    mirror.frame_submitted(5);
    CHECK(mirror.place(run.data(), run.size(), 1, false) == first);
    CHECK(mirror.stats().hits == 2);
    CHECK(mirror.stats().copies == 1);
    // A different length of the same address is another run.
    CHECK(mirror.place(run.data(), 50, 1, true) != first);
    CHECK(mirror.stats().copies == 2);
}

TEST_CASE("Resident mirror: a new epoch drops every copy; the pool is reused only once the GPU has passed it") {
    std::vector<uint8_t> pool(4096);
    ResidentMirror mirror;
    mirror.attach(pool.data(), pool.size());
    std::vector<uint8_t> run = bytes_of(64, 1);
    REQUIRE(mirror.place(run.data(), run.size(), 1, true));
    mirror.frame_submitted(10);
    CHECK(mirror.last_use_serial() == 10u);

    // A write: the guest bytes change and the epoch moves. While scene 10 may still read the pool, nothing is copied
    // over it and the run is drawn in place.
    run[0] = 0xEE;
    CHECK(mirror.place(run.data(), run.size(), 2, false) == nullptr);
    CHECK(mirror.stats().refusals == 1);
    mirror.frame_submitted(11);   // a frame that used no copy leaves the last use as it was
    CHECK(mirror.last_use_serial() == 10u);
    // Once it has passed, the pool starts over and the new bytes are copied.
    const uint8_t* fresh = mirror.place(run.data(), run.size(), 2, true);
    REQUIRE(fresh != nullptr);
    CHECK(fresh[0] == 0xEE);
    CHECK(mirror.stats().resets == 1);
}

TEST_CASE("Resident mirror: a full pool refuses until the GPU passes, and never starts over inside a frame that used it") {
    std::vector<uint8_t> pool(1024);
    ResidentMirror mirror;
    mirror.attach(pool.data(), pool.size());
    const std::vector<uint8_t> a = bytes_of(600, 3), b = bytes_of(600, 9);
    const uint8_t* in_a = mirror.place(a.data(), a.size(), 1, true);
    REQUIRE(in_a != nullptr);
    // b does not fit after a. The GPU has passed every earlier use, but this frame drew from a: no reset now.
    CHECK(mirror.place(b.data(), b.size(), 1, true) == nullptr);
    CHECK(std::memcmp(in_a, a.data(), a.size()) == 0);
    CHECK(mirror.stats().resets == 0);
    mirror.frame_submitted(3);
    // The next frame, while scene 3 is pending: still no reset.
    CHECK(mirror.place(b.data(), b.size(), 1, false) == nullptr);
    // Passed: start over with b.
    const uint8_t* in_b = mirror.place(b.data(), b.size(), 1, true);
    REQUIRE(in_b != nullptr);
    CHECK(std::memcmp(in_b, b.data(), b.size()) == 0);
    CHECK(mirror.stats().resets == 1);
    // A run larger than the whole pool is always drawn in place.
    const std::vector<uint8_t> huge = bytes_of(2048, 0);
    CHECK(mirror.place(huge.data(), huge.size(), 1, true) == nullptr);
}

TEST_CASE("Resident mirror: an unattached mirror places nothing") {
    ResidentMirror mirror;
    const std::vector<uint8_t> run = bytes_of(16, 0);
    CHECK_FALSE(mirror.attached());
    CHECK(mirror.place(run.data(), run.size(), 1, true) == nullptr);
    CHECK(mirror.stats().refusals == 0);
}

TEST_CASE("Resident mirror: copies stop at the frame's budget, and the rest are copied in later frames") {
    std::vector<uint8_t> pool(8192);
    ResidentMirror mirror;
    mirror.attach(pool.data(), pool.size(), nullptr, 1000);   // at most 1000 bytes copied a frame
    const std::vector<uint8_t> a = bytes_of(600, 1), b = bytes_of(600, 2);
    CHECK(mirror.place(a.data(), a.size(), 1, true) != nullptr);
    CHECK(mirror.place(b.data(), b.size(), 1, true) == nullptr);   // 1200 > 1000: drawn in place this frame
    CHECK(mirror.stats().refusals == 1);
    CHECK(mirror.place(a.data(), a.size(), 1, true) != nullptr);   // a hit costs nothing
    mirror.frame_submitted(1);
    CHECK(mirror.place(b.data(), b.size(), 1, true) != nullptr);   // the next frame's budget
    CHECK(mirror.stats().copies == 2);
}

TEST_CASE("Resident mirror: a full pool starts over at a frame's first run, at most once in kResetFrames") {
    // The whole-branch review: once full, every frame began with hits on old copies, so the pool never started over
    // (that needs no use yet in the frame) until a write moved the epoch, and new runs stayed in place for the level.
    // Now the first run of a frame may start it over when the GPU has passed it, no sooner than kResetFrames after
    // the last time, so a working set larger than the pool is copied once a second at most, not every frame.
    std::vector<uint8_t> pool(1024);
    ResidentMirror mirror;
    mirror.attach(pool.data(), pool.size());
    const std::vector<uint8_t> a = bytes_of(600, 1), b = bytes_of(600, 2);
    REQUIRE(mirror.place(a.data(), a.size(), 1, true) != nullptr);
    CHECK(mirror.place(b.data(), b.size(), 1, true) == nullptr);   // full; a was used this frame
    mirror.frame_submitted(1);
    uint32_t frames = 1;
    // Frames that start with a hit on a and then miss b: no start-over until kResetFrames have passed.
    while (frames < ResidentMirror::kResetFrames) {
        CHECK(mirror.place(a.data(), a.size(), 1, true) != nullptr);
        CHECK(mirror.place(b.data(), b.size(), 1, true) == nullptr);
        mirror.frame_submitted(++frames);
    }
    CHECK(mirror.stats().resets == 0);
    // Now the frame's first run starts the pool over: a is copied again, then b fits after it? No: 1024 holds one of
    // them, so b is still drawn in place, and the pool keeps the runs the frame uses first.
    const uint8_t* again = mirror.place(a.data(), a.size(), 1, true);
    REQUIRE(again != nullptr);
    CHECK(std::memcmp(again, a.data(), a.size()) == 0);
    CHECK(mirror.stats().resets == 1);
    // Not while the GPU may still read the pool.
    mirror.frame_submitted(++frames);
    for (uint32_t i = 0; i < ResidentMirror::kResetFrames; ++i) mirror.frame_submitted(++frames);
    CHECK(mirror.place(b.data(), b.size(), 1, false) == nullptr);
    CHECK(mirror.stats().resets == 1);
}
