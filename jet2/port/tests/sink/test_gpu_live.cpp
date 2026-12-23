// The reading of Razor's GPU live metrics (gxm/gpu_live.h): entries as libSceRazorHud lays them out, built by hand.
#include <cstring>
#include <string>
#include <vector>

#include "doctest.h"

#include "gpu_live.h"

using namespace jet2::gxm;

namespace {

constexpr uint32_t kOwn = 7;   // the process the totals are of

template <typename Entry>
void put(std::vector<uint8_t>& out, Entry entry, uint16_t type) {
    entry.header.bytes = sizeof entry;
    entry.header.type = type;
    const size_t at = out.size();
    out.resize(at + sizeof entry);
    memcpy(out.data() + at, &entry, sizeof entry);
}

LiveJob job(LiveJobType type, uint16_t scene, uint32_t frame, uint64_t start_us, uint64_t end_us, int8_t core = 0,
            uint32_t process = kOwn) {
    LiveJob entry = {};
    entry.type = static_cast<uint8_t>(type);
    entry.core = core;
    entry.scene = scene;
    entry.frame = frame;
    entry.start_us = start_us;
    entry.end_us = end_us;
    entry.process = process;
    return entry;
}

LiveFrame frame(uint32_t number, uint32_t duration_us, uint32_t active_us) {
    LiveFrame entry = {};
    entry.frame = number;
    entry.duration_us = duration_us;
    entry.active_us = active_us;
    return entry;
}

std::vector<std::string> lines_of(const std::vector<uint8_t>& data, uint32_t entries, uint32_t group, uint32_t lost = 0) {
    LiveTotals totals(kOwn, group);
    totals.add(data.data(), entries, static_cast<uint32_t>(data.size()), lost);
    return totals.lines();
}

}  // namespace

TEST_CASE("live: counts of group 2 are sums a frame, by scene and stage") {
    std::vector<uint8_t> data;
    for (uint32_t number = 10; number < 12; number++) {
        const uint64_t t = number * 100000ull;
        LiveJob vertex = job(LiveJobType::kVertex2, 0, number, t, t + 6000);
        vertex.values.counts[0] = 1000;   // primitives in
        vertex.values.counts[1] = 600;    // primitives out
        vertex.values.counts[2] = 3000;   // vertices in
        vertex.values.counts[3] = 2000;   // vertices out
        put(data, vertex, kLiveEntryJob);
        // the fragment job on two cores: 15 ms and 14 ms, 15.5 ms from the first start to the last end
        LiveJob first = job(LiveJobType::kFragment2, 0, number, t + 7000, t + 22000, 0);
        first.values.counts[0] = 800000;   // pixels before hidden surface removal
        first.values.counts[1] = 300000;   // pixels out
        first.values.counts[2] = 300000;   // samples out
        put(data, first, kLiveEntryJob);
        LiveJob second = job(LiveJobType::kFragment2, 0, number, t + 8500, t + 22500, 1);
        second.values.counts[0] = 400000;
        second.values.counts[1] = 222240;
        second.values.counts[2] = 222240;
        put(data, second, kLiveEntryJob);
        put(data, frame(number, 16667, 16000), kLiveEntryFrame);
    }
    const std::vector<std::string> lines = lines_of(data, 8, 2);
    REQUIRE(lines.size() == 3);
    CHECK(lines[0] == "gxm live (group 2): 2 frames, a frame 16.67 ms, GPU active 16.00 ms; parameter buffer peak 0 KB, "
                      "partial renders 0, vertex jobs paused 0; entries lost 0");
    CHECK(lines[1] == "gxm live scene 0 vertex: 1.0 jobs a frame, 6.00 ms on the cores, 6.00 ms first to last, "
                      "0 partial; primitives 1000 in 600 out, vertices 3000 in 2000 out");
    CHECK(lines[2] == "gxm live scene 0 fragment: 2.0 jobs a frame, 29.00 ms on the cores, 15.50 ms first to last, "
                      "0 partial; pixels 1200000 before HSR, 522240 out, 522240 samples");
}

TEST_CASE("live: shares of group 1 are means weighted by each job's time") {
    std::vector<uint8_t> data;
    LiveJob vertex = job(LiveJobType::kVertex1, 0, 5, 0, 4000);
    vertex.values.shares[0] = 50.0f;
    put(data, vertex, kLiveEntryJob);
    // 10 ms at 90% and 30 ms at 50%: 60% of the fragment time
    LiveJob first = job(LiveJobType::kFragment1, 0, 5, 5000, 15000, 0);
    first.values.shares[0] = 90.0f;
    first.values.shares[1] = 4.0f;    // dependent texture reads
    first.values.shares[2] = 40.0f;   // texture reads that are not
    put(data, first, kLiveEntryJob);
    LiveJob second = job(LiveJobType::kFragment1, 0, 5, 5000, 35000, 1);
    second.values.shares[0] = 50.0f;
    second.values.shares[1] = 0.0f;
    second.values.shares[2] = 20.0f;
    put(data, second, kLiveEntryJob);
    const std::vector<std::string> lines = lines_of(data, 3, 1);
    REQUIRE(lines.size() == 3);
    CHECK(lines[1] == "gxm live scene 0 vertex: 1.0 jobs a frame, 4.00 ms on the cores, 4.00 ms first to last, "
                      "0 partial; USSE 50.0% busy");
    CHECK(lines[2] == "gxm live scene 0 fragment: 2.0 jobs a frame, 40.00 ms on the cores, 30.00 ms first to last, "
                      "0 partial; USSE 60.0% busy, texture reads 1.0% dependent 25.0% not");
}

TEST_CASE("live: bytes of group 3, a second scene, firmware jobs and a partial render") {
    std::vector<uint8_t> data;
    LiveJob vertex = job(LiveJobType::kVertex3, 1, 5, 0, 2000);
    vertex.values.counts[0] = 512 * 1024;   // written by the tiling
    vertex.partial = 1;
    put(data, vertex, kLiveEntryJob);
    LiveJob fragment = job(LiveJobType::kFragment3, 1, 5, 3000, 9000);
    fragment.values.counts[0] = 256 * 1024;   // read by the ISP
    put(data, fragment, kLiveEntryJob);
    put(data, job(LiveJobType::kFirmware, 0, 5, 9000, 9100, 0, 0), kLiveEntryJob);   // the firmware's process is not ours
    LiveParameterBuffer buffer = {};
    buffer.peak_bytes = 3 * 1024 * 1024;
    buffer.partial_render = 1;
    buffer.vertex_paused = 1;
    put(data, buffer, kLiveEntryParameterBuffer);
    const std::vector<std::string> lines = lines_of(data, 4, 3, 2);
    REQUIRE(lines.size() == 4);
    CHECK(lines[0] == "gxm live (group 3): 1 frames, a frame 0.00 ms, GPU active 0.00 ms; parameter buffer peak 3072 KB, "
                      "partial renders 1, vertex jobs paused 1; entries lost 2");
    CHECK(lines[1] == "gxm live scene 1 vertex: 1.0 jobs a frame, 2.00 ms on the cores, 2.00 ms first to last, "
                      "1 partial; parameter buffer writes 512.0 KB");
    CHECK(lines[2] == "gxm live scene 1 fragment: 1.0 jobs a frame, 6.00 ms on the cores, 6.00 ms first to last, "
                      "0 partial; ISP reads 256.0 KB");
    CHECK(lines[3] == "gxm live firmware: 1.0 jobs a frame, 0.10 ms");
}

TEST_CASE("live: another process's jobs are counted and left out") {
    std::vector<uint8_t> data;
    put(data, job(LiveJobType::kVertex0, 0, 5, 0, 1000), kLiveEntryJob);
    put(data, job(LiveJobType::kVertex0, 0, 5, 0, 9000, 0, 99), kLiveEntryJob);
    const std::vector<std::string> lines = lines_of(data, 2, 0);
    REQUIRE(lines.size() == 3);
    CHECK(lines[1] == "gxm live scene 0 vertex: 1.0 jobs a frame, 1.00 ms on the cores, 1.00 ms first to last, 0 partial");
    CHECK(lines[2] == "gxm live other processes (such as 0x63): 1.0 jobs a frame, 9.00 ms on the cores; 0 frames of "
                      "their own, GPU active 0.00 ms");
}

TEST_CASE("live: a frame is one that has a job of ours; the frames of another process are told apart") {
    // Razor's overlay draws a scene of its own every frame, from another process and under frame numbers of its own.
    // Counted with ours, they halved every mean a frame (device run m30n-v1: 117 "frames" a second at 58 a second).
    std::vector<uint8_t> data;
    for (uint32_t pair = 0; pair < 2; pair++) {
        const uint32_t ours = 10 + 2 * pair, theirs = ours + 1;
        const uint64_t t = pair * 16667ull;
        LiveJob vertex = job(LiveJobType::kVertex2, 0, ours, t, t + 6000);
        vertex.values.counts[0] = 1000;
        put(data, vertex, kLiveEntryJob);
        put(data, frame(ours, 9000, 7000), kLiveEntryFrame);
        put(data, job(LiveJobType::kVertex2, 0, theirs, t + 9000, t + 9500, 0, 0x63), kLiveEntryJob);
        put(data, job(LiveJobType::kFragment2, 0, theirs, t + 9500, t + 10500, 0, 0x63), kLiveEntryJob);
        put(data, frame(theirs, 7667, 1500), kLiveEntryFrame);
    }
    const std::vector<std::string> lines = lines_of(data, 10, 2);
    REQUIRE(lines.size() == 3);
    // a frame of ours lasts until the next of ours: both kinds of frame entry lie end to end
    CHECK(lines[0] == "gxm live (group 2): 2 frames, a frame 16.67 ms, GPU active 7.00 ms; parameter buffer peak 0 KB, "
                      "partial renders 0, vertex jobs paused 0; entries lost 0");
    CHECK(lines[1] == "gxm live scene 0 vertex: 1.0 jobs a frame, 6.00 ms on the cores, 6.00 ms first to last, "
                      "0 partial; primitives 1000 in 0 out, vertices 0 in 0 out");
    CHECK(lines[2] == "gxm live other processes (such as 0x63): 2.0 jobs a frame, 1.50 ms on the cores; 2 frames of "
                      "their own, GPU active 1.50 ms");
}

TEST_CASE("live: the line names one of the other processes") {
    std::vector<uint8_t> data;
    put(data, job(LiveJobType::kVertex0, 0, 5, 0, 9000, 0, 0x63), kLiveEntryJob);
    const std::vector<std::string> lines = lines_of(data, 1, 0);
    REQUIRE(lines.size() == 2);
    CHECK(lines[1].find("gxm live other processes (such as 0x63): 1.0 jobs a frame, 9.00 ms") == 0);
}

TEST_CASE("live: a job of another group is lost, not misread") {
    // group 2's counts read as group 1's shares would be nonsense: such a job (left from before a change of group)
    // is counted with the entries lost
    std::vector<uint8_t> data;
    LiveJob counted = job(LiveJobType::kVertex2, 0, 5, 0, 1000);
    counted.values.counts[0] = 1000;
    put(data, counted, kLiveEntryJob);
    put(data, job(LiveJobType::kVertex1, 0, 5, 1000, 3000), kLiveEntryJob);
    const std::vector<std::string> lines = lines_of(data, 2, 1);
    REQUIRE(lines.size() == 2);
    CHECK(lines[0].find("; entries lost 1") + 16 == lines[0].size());
    CHECK(lines[1].find("1.0 jobs a frame, 2.00 ms on the cores") != std::string::npos);
}

TEST_CASE("live: lines() starts the totals again, and nothing added is no lines") {
    std::vector<uint8_t> data;
    put(data, job(LiveJobType::kVertex0, 0, 5, 0, 1000), kLiveEntryJob);
    LiveTotals totals(kOwn, 0);
    CHECK(totals.lines().empty());
    totals.add(data.data(), 1, static_cast<uint32_t>(data.size()), 0);
    CHECK(totals.lines().size() == 2);
    CHECK(totals.lines().empty());
}

TEST_CASE("live: an entry that says it is longer than the data, or shorter than its kind, ends the reading") {
    std::vector<uint8_t> data;
    put(data, job(LiveJobType::kVertex0, 0, 5, 0, 1000), kLiveEntryJob);
    put(data, job(LiveJobType::kVertex0, 0, 6, 0, 1000), kLiveEntryJob);
    LiveTotals cut(kOwn, 0);
    cut.add(data.data(), 2, static_cast<uint32_t>(data.size()) - 4, 0);   // the second entry is not whole
    CHECK(cut.lines()[0].find("1 frames") != std::string::npos);

    LiveEntryHeader small = {4, kLiveEntryJob, 0};   // smaller than a header: no way to step over it
    memcpy(data.data(), &small, sizeof small);
    LiveTotals stopped(kOwn, 0);
    stopped.add(data.data(), 2, static_cast<uint32_t>(data.size()), 0);
    CHECK(stopped.lines().empty());
}

TEST_CASE("live: an entry of a kind not known is stepped over by its size") {
    std::vector<uint8_t> data;
    LiveFrame unknown = {};
    put(data, unknown, 9);
    put(data, job(LiveJobType::kVertex0, 0, 5, 0, 1000), kLiveEntryJob);
    const std::vector<std::string> lines = lines_of(data, 2, 0);
    REQUIRE(lines.size() == 2);
    CHECK(lines[1].find("scene 0 vertex") != std::string::npos);
}
