// Multisampling (gxm/msaa.h): a scene with a depth buffer of several samples a pixel is drawn with them; without one
// the calls are those the other tests here assert line by line.
#include <doctest.h>

#include <cstdlib>
#include <string>
#include <vector>

#include "../../profile/ab_switch.h"
#include "sink_rig.h"

using namespace jet2::gxm;
using sink_test::Rig;

namespace {

using Lines = std::vector<std::string>;

// JET2_AB=JET2_GXM_MSAA for one test, started before its rig is made; turn() is its next change.
class Alternating {
public:
    Alternating() {
        setenv("JET2_AB", "JET2_GXM_MSAA", 1);
        jet2::ab::start(&ignore);
        jet2::ab::frame_end(now_);
    }
    ~Alternating() {
        unsetenv("JET2_AB");
        jet2::ab::start(&ignore);
    }
    // The other way round from the next look on (ab_switch.h: every three seconds).
    void turn() { jet2::ab::frame_end(now_ += 4000000); }

private:
    static void ignore(const char*) {}
    uint64_t now_ = 1;
};

// A colour target c1 and a depth buffer, d2; of more than one sample a pixel d3 is its surface with them.
struct Picture {
    gpu::Texture colour, depth;
    Picture(Rig& rig, uint32_t samples, uint32_t width = 640, uint32_t height = 480) {
        rig.create_target(colour, width, height, gpu::FORMAT_BGRA8, samples);
        rig.create_target(depth, width, height, gpu::FORMAT_DEPTH, samples);
        fake_gxm::clear_log();
    }
};

// The lines that say which scene runs how.
Lines scene_lines() {
    Lines out;
    for (const std::string& line : Rig::normalized())
        for (const char* prefix : {"begin_scene", "depth_set", "colour_scale"})
            if (line.rfind(prefix, 0) == 0) out.push_back(line);
    return out;
}

Lines fragment_programs() { return fake_gxm::lines("fprog "); }

bool multisampled_anywhere() {
    for (const std::string& line : fake_gxm::log())
        for (const char* mark : {"msaa", " 2x", ":2x", " 4x", ":4x"})
            if (line.find(mark) != std::string::npos) return true;
    return false;
}

// Draws into the targets and ends the frame with them; the depth surface's line of its scene.
std::string frame(Rig& rig, Picture& main) {
    fake_gxm::clear_log();
    rig.submit(rig.draw(&main.colour, &main.depth));   // no clear: it wants what the buffer held
    const Lines one = fake_gxm::lines("depth_set d2"), more = fake_gxm::lines("depth_set d3");
    rig.end_frame(main.colour, 640, 480);
    REQUIRE(one.size() + more.size() == 1);
    return one.empty() ? more[0] : one[0];
}

}  // namespace

TEST_CASE("with one sample a pixel there is no second depth surface, no scale change and no other render target") {
    Rig rig;
    gpu::Texture colour, depth;
    fake_gxm::clear_log();
    rig.create_target(colour, 960, 544);
    rig.create_target(depth, 960, 544, gpu::FORMAT_DEPTH);
    CHECK(fake_gxm::lines("depth_surface ").size() == 1);
    rig.clear_colour(colour);
    rig.clear_depth(depth);
    rig.submit(rig.draw(&colour, &depth));
    CHECK_FALSE(multisampled_anywhere());
    CHECK(fake_gxm::lines("colour_scale").empty());
    for (const uint32_t samples : {2u, 4u}) CHECK(fake_gxm::target_scenes(960, 544, samples) == 0);
}

TEST_CASE("a depth buffer's second surface lies over the same memory, laid out for its samples") {
    for (const uint32_t samples : {2u, 4u}) {
        Rig rig;
        fake_gxm::clear_log();
        gpu::Texture depth;
        rig.create_target(depth, 640, 480, gpu::FORMAT_DEPTH, samples);
        const Lines made = fake_gxm::lines("depth_surface ");
        REQUIRE(made.size() == 2);
        const std::string memory = made[0].substr(made[0].rfind(' ') + 1);
        CHECK(made[1] == "depth_surface d3 640x480 " + memory + (samples == 4 ? " 4x" : " 2x"));
    }
}

TEST_CASE("its scene takes the target, the downscale, the depth surface and the programs for its samples") {
    for (const std::string mode : {"2x", "4x"}) {
        Rig rig;
        Picture main(rig, mode == "4x" ? 4 : 2);
        rig.clear_colour(main.colour);
        rig.clear_depth(main.depth);
        rig.submit(rig.draw(&main.colour, &main.depth));
        CHECK(scene_lines() == Lines{"depth_set d3 load=0 store=1 z=0 s=0", "colour_scale c1 msaa",
                                     "begin_scene 640x480 colour=c1 depth=d3 sync=none " + mode});
        CHECK(fragment_programs() == Lines{"fprog f9:" + mode, "fprog f101:" + mode});   // the clear quad's, the draw's
        // A clear inside the open scene is a quad of it, with its samples as well.
        fake_gxm::clear_log();
        rig.clear_depth(main.depth);
        CHECK(fragment_programs() == Lines{"fprog f9:m15:" + mode});
    }
}

TEST_CASE("a scene without the game's depth, or with a depth buffer of one sample, has one sample a pixel") {
    Rig rig;
    Picture main(rig, 2);
    gpu::Texture shadow, shadow_depth;
    rig.create_target(shadow, 192, 145);                              // c2
    rig.create_target(shadow_depth, 192, 145, gpu::FORMAT_DEPTH);     // d4
    fake_gxm::clear_log();
    rig.submit(rig.draw(&shadow, &shadow_depth));
    rig.submit(rig.draw(&main.colour, nullptr));
    CHECK(scene_lines() == Lines{"depth_set d4 load=0 store=1 z=0 s=0",
                                 "begin_scene 192x145 colour=c2 depth=d4 sync=none",
                                 "depth_set d1 load=0 store=0 z=0 s=0",
                                 "begin_scene 640x480 colour=c1 depth=d1 sync=none"});
    CHECK_FALSE(multisampled_anywhere());
}

// Making one is slow (gxm_sink.cpp make_render_targets), and a boost's comes with the boost.
TEST_CASE("the first scene of the screen with more samples makes a boost's render target too") {
    Rig rig;
    for (const uint32_t samples : {2u, 4u, 2u}) {
        Picture main(rig, samples, 960, 544);
        rig.submit(rig.draw(&main.colour, &main.depth));
        rig.end_frame(main.colour, 960, 544);
        CHECK(fake_gxm::target_scenes(960, 544, samples) == GxmSink::kScenesPerTarget);
        CHECK(fake_gxm::target_scenes(768, 580, samples) == GxmSink::kScenesPerTarget);
        CHECK(fake_gxm::target_scenes(192, 145, samples) == 0);   // a shadow's scenes have one
        CHECK(rig.sink->stats().errors == 0);
    }
}

TEST_CASE("a picture drawn straight into a display buffer is downscaled there, its next use with one sample is not") {
    Alternating msaa;   // on for the first frames
    Rig rig;
    Picture main(rig, 2, 960, 544);
    const auto whole_frame = [&] {
        rig.clear_colour(main.colour);
        rig.clear_depth(main.depth);
        rig.submit(rig.draw(&main.colour, &main.depth));
        rig.end_frame(main.colour, 960, 544);
    };
    whole_frame();   // frame 0 finds the picture; from frame 1 it is drawn into the display buffer
    fake_gxm::clear_log();
    whole_frame();
    CHECK(fake_gxm::lines("colour_scale") == Lines{"colour_scale c101 msaa"});
    CHECK(fake_gxm::lines("begin_scene ") == Lines{"begin_scene 960x544 colour=c101 depth=d3 sync=sync1 2x"});
    whole_frame();   // display buffer 2
    whole_frame();   // display buffer 0
    msaa.turn();
    whole_frame();   // the switch is read at the frame's start, here at the end of this one
    fake_gxm::clear_log();
    whole_frame();   // one sample, into a display buffer that a 2x scene left downscaled
    CHECK(fake_gxm::lines("colour_scale") == Lines{"colour_scale c102 none"});
    CHECK(fake_gxm::lines("begin_scene ") == Lines{"begin_scene 960x544 colour=c102 depth=d2 sync=sync2"});
}

TEST_CASE("a switch turned within a frame changes the next one, not the one running") {
    Alternating msaa;
    Rig rig;
    Picture main(rig, 2);
    gpu::Texture other;
    rig.create_target(other, 640, 480);   // c2
    rig.submit(rig.draw(&main.colour, &main.depth));
    msaa.turn();
    fake_gxm::clear_log();
    rig.submit(rig.draw(&other, &main.depth));
    CHECK(fake_gxm::lines("begin_scene ") == Lines{"begin_scene 640x480 colour=c2 depth=d3 sync=none 2x"});
    rig.end_frame(other, 640, 480);
    fake_gxm::clear_log();
    rig.submit(rig.draw(&main.colour, &main.depth));
    CHECK(fake_gxm::lines("begin_scene ") == Lines{"begin_scene 640x480 colour=c1 depth=d2 sync=none"});
    CHECK(fragment_programs() == Lines{"fprog f101"});
}

TEST_CASE("a depth buffer stored with one sample a pixel is not loaded with more, nor the other way round") {
    Alternating msaa;
    Rig rig;
    Picture main(rig, 4);
    CHECK(frame(rig, main) == "depth_set d3 load=0 store=1 z=0 s=0");
    CHECK(frame(rig, main) == "depth_set d3 load=1 store=1 z=0 s=0");   // the same mode: loaded, as ever
    msaa.turn();
    CHECK(frame(rig, main) == "depth_set d3 load=1 store=1 z=0 s=0");   // the switch is read at the next frame's start
    CHECK(frame(rig, main) == "depth_set d2 load=0 store=1 z=0 s=0");
    CHECK(frame(rig, main) == "depth_set d2 load=1 store=1 z=0 s=0");
    msaa.turn();
    CHECK(frame(rig, main) == "depth_set d2 load=1 store=1 z=0 s=0");
    CHECK(frame(rig, main) == "depth_set d3 load=0 store=1 z=0 s=0");
    CHECK(frame(rig, main) == "depth_set d3 load=1 store=1 z=0 s=0");
}
