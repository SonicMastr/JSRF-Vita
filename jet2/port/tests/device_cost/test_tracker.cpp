// What the patched host/textures.cpp and host/device.cpp ask the tracker, and what it answers.
#include "doctest.h"

#include <string>
#include <vector>

#include "options.h"
#include "fast_hash.h"
#include "tracker.h"
#include "verifier.h"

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
        verified += why == TEXTURE_TURN;
    }
    CHECK(verified == 4);
    tracker.generations.written(TEXTURE);
    tracker.next_frame();
    CHECK(tracker.texture_check(TEXTURE, 100, seen, verify, 7, sample_seen, true) == TEXTURE_WRITTEN);
    CHECK(tracker.counters.texture_bytes == 100 + 100);   // a turn is counted where it is hashed
}

TEST_CASE("a texture found changed at a verification is logged once and hashed every time after") {
    s_log.clear();
    Tracker tracker(keep_line);
    tracker.schedule.set_interval(1);
    uint32_t seen = 0;
    uint64_t sample_seen = 0;
    Verify verify;
    tracker.texture_check(TEXTURE, 100, seen, verify, 7, sample_seen, false);
    CHECK(tracker.texture_check(TEXTURE, 100, seen, verify, 7, sample_seen, true) == TEXTURE_TURN);
    tracker.texture_hashed(TEXTURE_TURN, TEXTURE, false, 8, 8, 6);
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
    Verify verify;
    // new, and after a write: always
    CHECK(tracker.texture_needs_hash(TEXTURE_WRITTEN, memory.data(), memory.size(), verify, fast, false));
    CHECK(tracker.texture_needs_hash(TEXTURE_WRITTEN, memory.data(), memory.size(), verify, fast, true));
    CHECK_FALSE(tracker.texture_needs_hash(TEXTURE_UNCHANGED, memory.data(), memory.size(), verify, fast, true));
    // the first turn after a write has nothing to compare with; later turns only when the memory moved
    CHECK(tracker.texture_needs_hash(TEXTURE_VERIFY, memory.data(), memory.size(), verify, fast, true));
    CHECK_FALSE(tracker.texture_needs_hash(TEXTURE_VERIFY, memory.data(), memory.size(), verify, fast, true));
    memory[40] ^= 1;
    CHECK(tracker.texture_needs_hash(TEXTURE_VERIFY, memory.data(), memory.size(), verify, fast, true));
    // a write in between forgets what the last turn saw
    tracker.texture_needs_hash(TEXTURE_WRITTEN, memory.data(), memory.size(), verify, fast, true);
    CHECK(tracker.texture_needs_hash(TEXTURE_VERIFY, memory.data(), memory.size(), verify, fast, true));
    CHECK(tracker.counters.verify_bytes == 0);
    // a turn with no worker is hashed here, and counted here
    CHECK_FALSE(tracker.texture_needs_hash(TEXTURE_TURN, memory.data(), memory.size(), verify, fast, true));
    CHECK(tracker.counters.verify_bytes == memory.size());
    // no host texture yet (its creation failed): always
    CHECK(tracker.texture_needs_hash(TEXTURE_UNCHANGED, memory.data(), memory.size(), verify, fast, false));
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
    CHECK(tracker.geometry_due(verify, {}, {}, VERTICES));
    tracker.geometry_hashed(10, 100);
    CHECK(tracker.counters.index_bytes == 20);
    CHECK(tracker.counters.vertex_bytes == 200);
    CHECK(tracker.counters.verify_bytes == 110);
}

TEST_CASE("the report is one line a second with per-frame figures, and the counters start over") {
    Counters counters;
    char line[900];
    uint64_t now = 5000000;
    CHECK_FALSE(counters.end_frame(now, line, sizeof line));
    for (int frame = 0; frame < 9; frame++) {
        counters.draws += 600;
        counters.kept += 580;
        counters.texture_bytes += 4096;
        counters.sampled_draws += 40;
        counters.draw_us += 130;
        counters.prepare_us += 80;
        counters.hash_us += 700;
        counters.create_us += 350;
        now += 100000;
        CHECK_FALSE(counters.end_frame(now, line, sizeof line));
    }
    counters.draws += 600;
    counters.kept += 580;
    counters.texture_bytes += 4096;
    counters.sampled_draws += 40;
    counters.draw_us += 130;
    counters.prepare_us += 80;
    counters.hash_us += 700;
    counters.create_us += 350;
    CHECK(counters.end_frame(now + 100000, line, sizeof line));
    const std::string report = line;
    CHECK(report.find("10 frames, 100.0 ms") != std::string::npos);
    CHECK(report.find("draws 600 (kept 580)") != std::string::npos);
    // 130 us in 40 of 600 draws is 1.95 ms; hashing 0.70 and creation 0.35 are whole
    CHECK(report.find("draw calls 3.00 ms") != std::string::npos);
    CHECK(report.find("prepare 1.20") != std::string::npos);
    CHECK(report.find("hash 0.70") != std::string::npos);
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
    CHECK(options.verify_longest == 256);
    CHECK(apply_option(options, "--verify-longest", "1024"));
    CHECK(options.verify_longest == 1024);
    CHECK(apply_option(options, "--verify-longest", "0"));   // no longer waits
    CHECK(options.verify_longest == 0);
    CHECK_FALSE(apply_option(options, "--verify-longest", "long"));
    CHECK_FALSE(apply_option(options, "--verify-longest", "2000000"));
    CHECK(options.verify_longest == 0);
    CHECK_FALSE(apply_option(options, "--renderer", "gxm"));
    CHECK(options.verify_thread);
    CHECK(apply_option(options, "--verify-thread", "0"));
    CHECK_FALSE(options.verify_thread);
}

namespace {

// A texture or a buffer as the patched sources hold it, and its turn's path through the worker.
struct Watched {
    std::vector<uint8_t> memory = std::vector<uint8_t>(4096, 5);
    Verify verify;
    uint32_t seen = 0;
    uint64_t sample = 0, fast = 0;
    uintptr_t data() const { return reinterpret_cast<uintptr_t>(memory.data()); }
    Range range() const { return { memory.data(), memory.size(), hash_bytes(memory.data(), memory.size()) }; }
    int check(Tracker & tracker, bool has_texture = true) {
        return tracker.texture_check(data(), memory.size(), seen, verify, 7, sample, has_texture);
    }
    bool needs_hash(Tracker & tracker, int why) {
        return tracker.texture_needs_hash(why, memory.data(), memory.size(), verify, fast, true);
    }
};

}  // namespace

TEST_CASE("a suspect that is never used again does not keep later ones from being heard") {
    Suspects suspects;
    std::vector<int> keys(Suspects::SIZE + 2);
    for (unsigned at = 0; at < Suspects::SIZE; at++) suspects.add(&keys[at]);
    CHECK(suspects.take(&keys[1]));   // taken from the middle: the others keep their order
    suspects.add(&keys[Suspects::SIZE]);
    suspects.add(&keys[Suspects::SIZE + 1]);
    CHECK(suspects.take(&keys[Suspects::SIZE]));
    CHECK(suspects.take(&keys[Suspects::SIZE + 1]));
    CHECK_FALSE(suspects.take(&keys[0]));   // the oldest made room
    CHECK(suspects.take(&keys[2]));
}

TEST_CASE("with a worker a texture's turn hashes nothing here, and a change it finds is confirmed here") {
    s_log.clear();
    static Verifier verifier;
    Tracker tracker(keep_line);
    tracker.verifier = &verifier;
    tracker.schedule.set_interval(1);
    Watched texture;
    texture.check(tracker, false);
    texture.fast = hash_bytes(texture.memory.data(), texture.memory.size());   // made with the host texture

    int why = texture.check(tracker);
    CHECK(why == TEXTURE_TURN);
    CHECK_FALSE(texture.needs_hash(tracker, why));
    CHECK(tracker.counters.verify_bytes == 0);
    CHECK(tracker.queued_since_last_ask());
    CHECK_FALSE(tracker.queued_since_last_ask());
    verifier.run();
    tracker.next_frame();
    CHECK(texture.check(tracker) == TEXTURE_TURN);
    CHECK(tracker.counters.verified_off_thread == texture.memory.size());

    texture.memory[100]++;   // no call announces it, and no sampled word sees it
    texture.needs_hash(tracker, TEXTURE_TURN);
    verifier.run();
    tracker.next_frame();
    CHECK(tracker.counters.suspects == 1);
    why = texture.check(tracker);
    CHECK(why == TEXTURE_VERIFY);
    CHECK(texture.needs_hash(tracker, why));
    tracker.texture_hashed(why, texture.data(), true, 32, 32, 6);
    CHECK(tracker.counters.unnoticed_textures == 1);
    CHECK(texture.check(tracker) == TEXTURE_WRITTEN);   // demoted
}

TEST_CASE("a worker's report about memory written with notice since is ignored") {
    static Verifier verifier;
    Tracker tracker(keep_line);
    tracker.verifier = &verifier;
    tracker.schedule.set_interval(1);
    Watched texture;
    texture.check(tracker, false);
    texture.fast = hash_bytes(texture.memory.data(), texture.memory.size());
    texture.needs_hash(tracker, texture.check(tracker));
    texture.memory[100]++;
    verifier.run();
    tracker.generations.written(texture.data());
    tracker.next_frame();
    CHECK(tracker.counters.suspects == 0);
}

TEST_CASE("a turn with no hash to compare with is hashed here, and a full queue skips the turn") {
    static Verifier verifier;
    Tracker tracker(keep_line);
    tracker.verifier = &verifier;
    Watched texture;
    CHECK(texture.needs_hash(tracker, TEXTURE_TURN));   // fast is 0
    CHECK(texture.fast != 0);
    CHECK_FALSE(tracker.queued_since_last_ask());
    for (uint32_t turn = 0; turn < Verifier::QUEUE + 3; turn++) CHECK_FALSE(texture.needs_hash(tracker, TEXTURE_TURN));
    CHECK(tracker.counters.queue_full == 4);
}

TEST_CASE("a turn the full queue refused comes again within the interval, and its wait is no longer") {
    static Verifier verifier;   // never run here, so its queue fills
    Tracker tracker(keep_line);
    tracker.verifier = &verifier;
    tracker.schedule.set_interval(4);
    tracker.schedule.set_longest(64);
    Watched vertices, indices;
    std::vector<Verify> fillers(Verifier::QUEUE);
    for (Verify & filler : fillers) tracker.geometry_started(filler);
    Verify verify;
    tracker.geometry_started(verify);
    for (int frame = 0; frame < 4; frame++) tracker.next_frame();
    for (Verify & filler : fillers)
        CHECK_FALSE(tracker.geometry_due(filler, vertices.range(), indices.range(), vertices.data()));
    const uint32_t refused = tracker.counters.queue_full;
    CHECK(refused >= 1);
    CHECK(fillers.front().wait == 8);   // queued: it waits twice as long for its next turn
    CHECK_FALSE(tracker.geometry_due(verify, vertices.range(), indices.range(), vertices.data()));
    CHECK(tracker.counters.queue_full == refused + 1);
    CHECK(verify.wait == 0);
    unsigned frames = 0;
    while (tracker.counters.queue_full == refused + 1 && frames < 10) {
        tracker.next_frame();
        frames++;
        tracker.geometry_due(verify, vertices.range(), indices.range(), vertices.data());
    }
    CHECK(frames <= 4);
}

TEST_CASE("with a worker a kept draw's turn is queued, and a change it finds makes its next use hash it") {
    static Verifier verifier;
    Tracker tracker(keep_line);
    tracker.verifier = &verifier;
    tracker.schedule.set_interval(1);
    Watched vertices, indices;
    Verify verify;
    CHECK_FALSE(tracker.geometry_due(verify, vertices.range(), indices.range(), vertices.data()));
    verifier.run();
    tracker.next_frame();
    CHECK_FALSE(tracker.geometry_due(verify, vertices.range(), indices.range(), vertices.data()));
    const Range made_from = indices.range();   // what the kept entry holds
    indices.memory[9]++;
    verifier.run();                            // the job queued above reads the changed indices
    tracker.next_frame();
    CHECK(tracker.counters.suspects == 1);
    Verify other;
    tracker.geometry_started(other);
    tracker.schedule.set_interval(0);
    CHECK_FALSE(tracker.geometry_due(other, vertices.range(), made_from, vertices.data()));
    CHECK(tracker.geometry_due(verify, vertices.range(), made_from, vertices.data()));
    CHECK_FALSE(tracker.geometry_due(verify, vertices.range(), made_from, vertices.data()));
}

// A kept draw's sample left to the worker (tracker.h look_later): the draw reads no word of the game's memory.
TEST_CASE("a sample left to the worker is looked at there, and a changed word makes the next use hash the draw") {
    static Verifier verifier;
    Tracker tracker(keep_line);
    tracker.verifier = &verifier;
    tracker.schedule.set_interval(0);   // no turns: only the sample can find the change
    Watched vertices, indices;
    jet2::device::GeometrySample samples;
    samples.take(vertices.range().data, vertices.range().bytes, indices.range().data, indices.range().bytes);
    Verify verify;
    const uint32_t generation = tracker.generations.of(vertices.data());
    const Range made_from = indices.range();
    for (unsigned use = 0; use < 4; use++)
        CHECK(tracker.look_later(samples, verify, vertices.range(), made_from, vertices.data(), generation));
    tracker.next_frame();   // publishes what was noted
    CHECK(tracker.queued_since_last_ask());
    verifier.run();
    tracker.next_frame();
    CHECK(tracker.counters.suspects == 0);
    CHECK_FALSE(tracker.geometry_due(verify, vertices.range(), made_from, vertices.data()));

    vertices.memory[0]++;   // the first word, the place of one of the next four uses
    for (unsigned use = 0; use < 4; use++)
        CHECK(tracker.look_later(samples, verify, vertices.range(), made_from, vertices.data(), generation));
    tracker.next_frame();
    verifier.run();
    tracker.next_frame();
    CHECK(tracker.counters.suspects == 1);
    CHECK(tracker.geometry_due(verify, vertices.range(), made_from, vertices.data()));

    indices.memory[0]++;
    for (unsigned use = 0; use < 4; use++)
        CHECK(tracker.look_later(samples, verify, vertices.range(), made_from, vertices.data(), generation));
    tracker.next_frame();
    verifier.run();
    tracker.generations.written(vertices.data());   // announced since: the report is of no interest
    tracker.next_frame();
    CHECK(tracker.counters.suspects == 1);
}

TEST_CASE("without a worker, or for a buffer under four bytes, the caller looks at the sample itself") {
    Tracker tracker(keep_line);
    Watched vertices, indices;
    jet2::device::GeometrySample samples;
    Verify verify;
    CHECK_FALSE(tracker.look_later(samples, verify, vertices.range(), indices.range(), vertices.data(), 1));
    static Verifier verifier;
    tracker.verifier = &verifier;
    CHECK_FALSE(tracker.look_later(samples, verify, vertices.range(), { indices.range().data, 2 }, vertices.data(), 1));
    CHECK(tracker.look_later(samples, verify, vertices.range(), { nullptr, 0 }, vertices.data(), 1));
    // a worker that does not run: the notes fill up, and the caller looks itself again
    unsigned noted = 0;
    while (noted < 100000 &&
           tracker.look_later(samples, verify, vertices.range(), indices.range(), vertices.data(), 1))
        noted++;
    CHECK(noted >= 2000);   // a frame's kept draws and more
    CHECK(noted < 100000);
}

TEST_CASE("the worker is woken while a frame's samples are noted, not only at its end") {
    static Verifier verifier;
    static int wakes;
    wakes = 0;
    Tracker tracker(keep_line);
    tracker.verifier = &verifier;
    tracker.wake = [] { wakes++; };
    Watched vertices, indices;
    jet2::device::GeometrySample samples;
    Verify verify;
    for (unsigned draw = 0; draw < 1000; draw++)
        CHECK(tracker.look_later(samples, verify, vertices.range(), indices.range(), vertices.data(), 1));
    CHECK(wakes >= 2);
    CHECK(wakes <= 20);
}

// One changed mesh drawn many times a frame is reported by each of its looks.
TEST_CASE("a suspect reported many times is one, and keeps no other out") {
    static Verifier verifier;
    Tracker tracker(keep_line);
    tracker.verifier = &verifier;
    tracker.schedule.set_interval(0);
    Watched often, once, indices;
    jet2::device::GeometrySample often_samples, once_samples;
    often_samples.take(often.range().data, often.range().bytes, nullptr, 0);
    once_samples.take(once.range().data, once.range().bytes, nullptr, 0);
    Verify often_verify, once_verify;
    for (uint8_t & byte : once.memory) byte++;
    for (uint8_t & byte : often.memory) byte++;
    CHECK(tracker.look_later(once_samples, once_verify, once.range(), { nullptr, 0 }, once.data(),
                             tracker.generations.of(once.data())));
    for (unsigned draw = 0; draw < 40; draw++)
        CHECK(tracker.look_later(often_samples, often_verify, often.range(), { nullptr, 0 }, often.data(),
                                 tracker.generations.of(often.data())));
    tracker.next_frame();
    verifier.run();
    tracker.next_frame();
    CHECK(tracker.suspected(once_verify));
    CHECK(tracker.geometry_due(often_verify, often.range(), { nullptr, 0 }, often.data()));
    CHECK_FALSE(tracker.suspected(often_verify));
}

// The kept table's draw (device_patches.py DRAW_HOT) sees a changed word itself when the looks are full.
TEST_CASE("a draw that finds a change itself has it hashed at the same use") {
    Tracker tracker(keep_line);
    tracker.schedule.set_interval(0);
    Watched vertices, indices;
    Verify verify;
    tracker.suspect(verify);
    CHECK(tracker.suspected(verify));
    CHECK(tracker.geometry_due(verify, vertices.range(), indices.range(), vertices.data()));
    CHECK_FALSE(tracker.geometry_due(verify, vertices.range(), indices.range(), vertices.data()));
}
