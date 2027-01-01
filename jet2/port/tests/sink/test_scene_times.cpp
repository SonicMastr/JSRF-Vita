#include <atomic>
#include <string>
#include <vector>

#include "doctest.h"
#include "fake_gxm.h"
#include "scene_times.h"

using jet2::gxm::Notification;
using jet2::gxm::SceneInfo;
using jet2::gxm::SceneTimes;

TEST_CASE("scene times: two waiters stamp each scene and the report has a line a place") {
    volatile uint32_t words[SceneTimes::kWords];
    jet2::gxm::CvWakeSignal vertex_wake, fragment_wake;
    SceneTimes times(words, vertex_wake, fragment_wake);

    SceneInfo info;
    info.width = 640;
    info.height = 480;
    info.colour = info.depth = info.depth_store = true;
    info.draws = 4;
    for (uint32_t frame = 0; frame < 2; ++frame) {
        for (uint32_t place = 0; place < 2; ++place) {
            Notification vertex{}, fragment{};
            REQUIRE(times.prepare(vertex, fragment));
            CHECK((vertex.address != fragment.address));
            CHECK(vertex.value != 0);
            info.samples = place == 1 ? 2 : 1;
            times.submitted(info, place);
        }
    }
    times.stop();   // each waiter's body now ends once it has stamped every scene (the fake's waits return at once)
    times.wait_stage(SceneTimes::kVertex);
    times.wait_stage(SceneTimes::kFragment);

    std::vector<std::string> lines;
    times.report(
        [](void* context, const char* line) { static_cast<std::vector<std::string>*>(context)->push_back(line); },
        &lines);
    REQUIRE(lines.size() == 2);
    CHECK(lines[0].find("gxm scene 0 (x2): 640x480 colour format 0, depth D24S8 load 0 store 1") == 0);
    CHECK(lines[0].find("4 draws") != std::string::npos);
    CHECK(lines[1].find("gxm scene 1 (x2)") == 0);
    // One form for both modes, so that tools/razor/ab_lines.py puts a scene's lines of both halves of a run together.
    CHECK(lines[0].find(", msaa 1x,") != std::string::npos);
    CHECK(lines[1].find(", msaa 2x,") != std::string::npos);
}

TEST_CASE("scene times: the mean of a frame's vertex jobs is published every 30 frames") {
    volatile uint32_t words[SceneTimes::kWords];
    jet2::gxm::CvWakeSignal vertex_wake, fragment_wake;
    SceneTimes times(words, vertex_wake, fragment_wake);
    std::atomic<uint32_t> published{0};
    times.publish_vertex_job(&published);
    times.stop();   // a waiter's body stamps what has been submitted and returns
    const auto scene = [&times](uint32_t place, uint64_t vertex_us) {
        Notification vertex{}, fragment{};
        REQUIRE(times.prepare(vertex, fragment));
        times.submitted(SceneInfo{}, place);
        fake_gxm::advance_time(vertex_us);
        times.wait_stage(SceneTimes::kVertex);
        times.wait_stage(SceneTimes::kFragment);
    };
    // two scenes a frame; a frame is complete once the next one's first scene is seen
    for (uint32_t frame = 0; frame < SceneTimes::kMeanFrames; ++frame) {
        scene(0, 14000);
        scene(1, 2000);
    }
    CHECK(published.load() == 0);
    scene(0, 500);
    scene(1, 0);   // its prepare collects the frame's first scene
    CHECK(published.load() >= 16000);
    CHECK(published.load() < 16100);
    // the next 30 are a mean of their own
    scene(1, 0);
    for (uint32_t frame = 0; frame < SceneTimes::kMeanFrames; ++frame) scene(0, 4000);
    scene(1, 0);
    CHECK(published.load() >= 3800);   // 500 of the first of them, 4000 of the others
    CHECK(published.load() < 4000);
}

TEST_CASE("scene times: with every job waiting a scene goes untimed") {
    volatile uint32_t words[SceneTimes::kWords];
    jet2::gxm::CvWakeSignal vertex_wake, fragment_wake;
    SceneTimes times(words, vertex_wake, fragment_wake);
    Notification vertex{}, fragment{};
    for (uint32_t i = 0; i < SceneTimes::kJobs; ++i) {
        REQUIRE(times.prepare(vertex, fragment));
        times.submitted(SceneInfo{}, 0);
    }
    CHECK_FALSE(times.prepare(vertex, fragment));
}

TEST_CASE("scene times: a shared word is looked at in halving steps, and finely once its time has come") {
    using jet2::gxm::kFinestPollUs;
    using jet2::gxm::shared_poll_us;
    // the scene before took 16 ms: half of what is left each time
    CHECK(shared_poll_us(0, 16000) == 8000);
    CHECK(shared_poll_us(8000, 16000) == 4000);
    CHECK(shared_poll_us(12000, 16000) == 2000);
    // from 400 us before its time, and past it, the finest step
    CHECK(shared_poll_us(15600, 16000) == kFinestPollUs);
    CHECK(shared_poll_us(15900, 16000) == kFinestPollUs);
    CHECK(shared_poll_us(16000, 16000) == kFinestPollUs);
    CHECK(shared_poll_us(40000, 16000) == kFinestPollUs);
    // nothing known of the scene before (the first one): the finest step
    CHECK(shared_poll_us(0, 0) == kFinestPollUs);
    // a scene that sat in the queue for seconds (a load) does not make the next one's steps long
    CHECK(shared_poll_us(0, 3000000) == jet2::gxm::kLongestPollUs);

    // The looks at a scene that takes as long as the one before: a handful, where the fixed step took 80.
    uint64_t waited = 0;
    int looks = 0;
    while (waited < 16000) {
        waited += shared_poll_us(waited, 16000);
        ++looks;
    }
    CHECK(looks <= 8);
    CHECK(waited - 16000 < kFinestPollUs);   // stamped within the finest step of its end
}
