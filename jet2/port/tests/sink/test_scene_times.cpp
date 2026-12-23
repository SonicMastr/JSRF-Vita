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
