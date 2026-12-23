// What the patched host/textures.cpp and host/device.cpp ask the tracker, and what it answers.
#include "doctest.h"

#include <string>
#include <vector>

#include "options.h"
#include "tracker.h"

using namespace jet2::device;

namespace {

std::vector<std::string> s_log;
void keep_line(const char * line) { s_log.push_back(line); }

constexpr uintptr_t TEXTURE = 0x84000000, VERTICES = 0x85000000, INDICES = 0x86000000;

}  // namespace

TEST_CASE("a texture is hashed when new, after a write, and at its verification turn only") {
    Tracker tracker(keep_line);
    tracker.schedule.set_interval(4);
    uint32_t seen = 0;
    uint64_t sample_seen = 0;
    Verify verify;
    CHECK(tracker.texture_check(TEXTURE, 100, seen, verify, 7, sample_seen, false) == TEXTURE_WRITTEN);
    tracker.texture_hashed(TEXTURE_WRITTEN, TEXTURE, false, 8, 8, 6);
    int verified = 0;
    for (int frame = 0; frame < 16; frame++) {
        tracker.next_frame();
        const int why = tracker.texture_check(TEXTURE, 100, seen, verify, 7, sample_seen, true);
        CHECK(why != TEXTURE_WRITTEN);
        verified += why == TEXTURE_VERIFY;
    }
    CHECK(verified == 4);
    tracker.generations.written(TEXTURE);
    tracker.next_frame();
    CHECK(tracker.texture_check(TEXTURE, 100, seen, verify, 7, sample_seen, true) == TEXTURE_WRITTEN);
    CHECK(tracker.counters.texture_bytes == 100 + 4 * 100 + 100);
    CHECK(tracker.counters.verify_bytes == 4 * 100);
}

TEST_CASE("a texture found changed at a verification is logged once and hashed every time after") {
    s_log.clear();
    Tracker tracker(keep_line);
    tracker.schedule.set_interval(1);
    uint32_t seen = 0;
    uint64_t sample_seen = 0;
    Verify verify;
    tracker.texture_check(TEXTURE, 100, seen, verify, 7, sample_seen, false);
    CHECK(tracker.texture_check(TEXTURE, 100, seen, verify, 7, sample_seen, true) == TEXTURE_VERIFY);
    tracker.texture_hashed(TEXTURE_VERIFY, TEXTURE, false, 8, 8, 6);
    CHECK(s_log.empty());
    tracker.texture_hashed(TEXTURE_VERIFY, TEXTURE, true, 256, 128, 6);
    REQUIRE(s_log.size() == 1);
    CHECK(s_log[0].find("unnoticed") != std::string::npos);
    CHECK(s_log[0].find("256x128") != std::string::npos);
    CHECK(tracker.counters.unnoticed_textures == 1);
    CHECK(tracker.texture_check(TEXTURE, 100, seen, verify, 7, sample_seen, true) == TEXTURE_WRITTEN);
    tracker.texture_hashed(TEXTURE_WRITTEN, TEXTURE, true, 256, 128, 6);
    CHECK(s_log.size() == 1);
}

TEST_CASE("a texture whose sampled words changed is hashed at that use, not at its turn") {
    Tracker tracker(keep_line);
    tracker.schedule.set_interval(1000);
    uint32_t seen = 0;
    uint64_t sample_seen = 0;
    Verify verify;
    tracker.texture_check(TEXTURE, 100, seen, verify, 7, sample_seen, false);
    CHECK(tracker.texture_check(TEXTURE, 100, seen, verify, 7, sample_seen, true) == TEXTURE_UNCHANGED);
    CHECK(tracker.texture_check(TEXTURE, 100, seen, verify, 8, sample_seen, true) == TEXTURE_VERIFY);
    CHECK(tracker.texture_check(TEXTURE, 100, seen, verify, 8, sample_seen, true) == TEXTURE_UNCHANGED);
}

TEST_CASE("Jet2's hash is made after a write, and at a turn only when the faster hash moved") {
    Tracker tracker(keep_line);
    std::vector<uint8_t> memory(64, 3);
    uint64_t fast = 123;
    // new, and after a write: always
    CHECK(tracker.texture_needs_hash(TEXTURE_WRITTEN, memory.data(), memory.size(), fast, false));
    CHECK(tracker.texture_needs_hash(TEXTURE_WRITTEN, memory.data(), memory.size(), fast, true));
    CHECK_FALSE(tracker.texture_needs_hash(TEXTURE_UNCHANGED, memory.data(), memory.size(), fast, true));
    // the first turn after a write has nothing to compare with; later turns only when the memory moved
    CHECK(tracker.texture_needs_hash(TEXTURE_VERIFY, memory.data(), memory.size(), fast, true));
    CHECK_FALSE(tracker.texture_needs_hash(TEXTURE_VERIFY, memory.data(), memory.size(), fast, true));
    memory[40] ^= 1;
    CHECK(tracker.texture_needs_hash(TEXTURE_VERIFY, memory.data(), memory.size(), fast, true));
    // a write in between forgets what the last turn saw
    tracker.texture_needs_hash(TEXTURE_WRITTEN, memory.data(), memory.size(), fast, true);
    CHECK(tracker.texture_needs_hash(TEXTURE_VERIFY, memory.data(), memory.size(), fast, true));
    // no host texture yet (its creation failed): always
    CHECK(tracker.texture_needs_hash(TEXTURE_UNCHANGED, memory.data(), memory.size(), fast, false));
}

TEST_CASE("a mission load makes every texture and demotion start over") {
    Tracker tracker(keep_line);
    tracker.schedule.set_interval(0);
    uint32_t seen = 0;
    uint64_t sample_seen = 0;
    Verify verify;
    tracker.texture_check(TEXTURE, 100, seen, verify, 7, sample_seen, false);
    CHECK(tracker.texture_check(TEXTURE, 100, seen, verify, 7, sample_seen, true) == TEXTURE_UNCHANGED);
    tracker.geometry_changed(false, VERTICES, 32, 30, 10, nullptr);
    CHECK(tracker.geometry_demoted(VERTICES));
    tracker.generations.everything_written();
    CHECK(tracker.texture_check(TEXTURE, 100, seen, verify, 7, sample_seen, true) == TEXTURE_WRITTEN);
    CHECK_FALSE(tracker.geometry_demoted(VERTICES));
}

TEST_CASE("geometry changed with its generations unchanged is unnoticed and demoted; noted changes are not") {
    s_log.clear();
    Tracker tracker(keep_line);
    tracker.geometry_changed(true, VERTICES, 32, 30, 10, nullptr);
    CHECK_FALSE(tracker.geometry_demoted(VERTICES));
    CHECK(tracker.counters.dropped == 1);
    CHECK(s_log.empty());
    tracker.geometry_changed(false, VERTICES, 32, 30, 10, reinterpret_cast<const void *>(0x81001234));
    CHECK(tracker.geometry_demoted(VERTICES));
    CHECK(tracker.counters.unnoticed_geometry == 1);
    REQUIRE(s_log.size() == 1);
    CHECK(s_log[0].find("unnoticed") != std::string::npos);
    CHECK(s_log[0].find("81001234") != std::string::npos);
}

TEST_CASE("a draw not yet kept is hashed only when its resources were not written since its last use") {
    Tracker tracker(keep_line);
    uint32_t index_seen = 0, vertex_seen = 0;
    const uint32_t index = tracker.generations.of(INDICES), vertex = tracker.generations.of(VERTICES);
    CHECK(tracker.geometry_written_since(index, vertex, index_seen, vertex_seen));   // first use
    CHECK_FALSE(tracker.geometry_written_since(index, vertex, index_seen, vertex_seen));
    tracker.generations.written(VERTICES);
    const uint32_t moved = tracker.generations.of(VERTICES);
    CHECK(tracker.geometry_written_since(index, moved, index_seen, vertex_seen));
    CHECK_FALSE(tracker.geometry_written_since(index, moved, index_seen, vertex_seen));
    // a draw without indices has the constant generation 1 for them
    uint32_t none_seen = 0, its_vertex_seen = 0;
    CHECK(tracker.geometry_written_since(1, moved, none_seen, its_vertex_seen));
    CHECK_FALSE(tracker.geometry_written_since(1, moved, none_seen, its_vertex_seen));
}

TEST_CASE("bytes hashed at a verification turn are counted as verification too") {
    Tracker tracker(keep_line);
    tracker.schedule.set_interval(1);
    Verify verify;
    tracker.geometry_started(verify);
    tracker.geometry_hashed(10, 100);
    CHECK(tracker.counters.verify_bytes == 0);
    CHECK(tracker.geometry_due(verify));
    tracker.geometry_hashed(10, 100);
    CHECK(tracker.counters.index_bytes == 20);
    CHECK(tracker.counters.vertex_bytes == 200);
    CHECK(tracker.counters.verify_bytes == 110);
}

TEST_CASE("the report is one line a second with per-frame figures, and the counters start over") {
    Counters counters;
    char line[600];
    uint64_t now = 5000000;
    CHECK_FALSE(counters.end_frame(now, line, sizeof line));
    for (int frame = 0; frame < 9; frame++) {
        counters.draws += 600;
        counters.kept += 580;
        counters.texture_bytes += 4096;
        counters.draw_us += 3000;
        now += 100000;
        CHECK_FALSE(counters.end_frame(now, line, sizeof line));
    }
    counters.draws += 600;
    counters.kept += 580;
    counters.texture_bytes += 4096;
    counters.draw_us += 3000;
    CHECK(counters.end_frame(now + 100000, line, sizeof line));
    const std::string report = line;
    CHECK(report.find("10 frames, 100.0 ms") != std::string::npos);
    CHECK(report.find("draws 600 (kept 580)") != std::string::npos);
    CHECK(report.find("draw calls 3.00 ms") != std::string::npos);
    CHECK(report.find("texture 4 ") != std::string::npos);
    CHECK(report.find('\n') == std::string::npos);
    CHECK(counters.draws == 0);
    CHECK(counters.texture_bytes == 0);
}

TEST_CASE("options: device timing and the verification interval") {
    Options options;
    CHECK_FALSE(options.timing);
    CHECK(options.verify_interval == 32);
    CHECK(apply_option(options, "--device-timing", "1"));
    CHECK(options.timing);
    CHECK(apply_option(options, "--device-timing", "off"));
    CHECK_FALSE(options.timing);
    CHECK(apply_option(options, "--verify-kept", "all"));
    CHECK(options.verify_interval == 1);
    CHECK(options.verify_all);
    CHECK(apply_option(options, "--verify-kept", "64"));
    CHECK(options.verify_interval == 64);
    CHECK_FALSE(options.verify_all);
    CHECK(apply_option(options, "--verify-kept", "off"));
    CHECK(options.verify_interval == 0);
    CHECK_FALSE(apply_option(options, "--verify-kept", "often"));
    CHECK(options.verify_interval == 0);
    CHECK_FALSE(apply_option(options, "--renderer", "gxm"));
}
