// JET2_GXM_MSAA (gxm/msaa.h): with it the scenes of the game's picture are drawn with 2x multisampling; without it the
// calls are those of today, which the other tests here assert line by line.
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

// The environment of one test, read before its rig is made: the switch fixed, or listed in JET2_AB to be turned between
// frames with turn().
class Msaa {
public:
    explicit Msaa(const char* value, const char* list = nullptr) {
        set("JET2_GXM_MSAA", value);
        set("JET2_AB", list);
        jet2::ab::start(&ignore);
        jet2::ab::frame_end(now_);
    }
    ~Msaa() {
        unsetenv("JET2_GXM_MSAA");
        unsetenv("JET2_AB");
        jet2::ab::start(&ignore);
    }
    // The other way round from the next look on (ab_switch.h: every three seconds).
    void turn() { jet2::ab::frame_end(now_ += 4000000); }

private:
    static void set(const char* name, const char* value) { value ? setenv(name, value, 1) : unsetenv(name); }
    static void ignore(const char*) {}
    uint64_t now_ = 1;
};

// The back buffer's size of the game, c1 and depth surface d2; with the switch possible, d3 is its 2x one.
struct Picture {
    gpu::Texture colour, depth;
    explicit Picture(Rig& rig) {
        rig.create_target(colour, 640, 480);
        rig.create_target(depth, 640, 480, gpu::FORMAT_DEPTH);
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
        if (line.find(" msaa") != std::string::npos || line.find(":2x") != std::string::npos) return true;
    return false;
}

}  // namespace

TEST_CASE("with the switch off there is no 2x target, no second depth surface and no scale change") {
    Msaa msaa(nullptr);
    Rig rig;
    CHECK(fake_gxm::target_scenes(960, 544, true) == 0);
    CHECK(fake_gxm::target_scenes(768, 580, true) == 0);
    Picture main(rig);
    rig.clear_colour(main.colour);
    rig.clear_depth(main.depth);
    rig.submit(rig.draw(&main.colour, &main.depth));
    CHECK_FALSE(multisampled_anywhere());
    CHECK(fake_gxm::lines("colour_scale").empty());
    CHECK(main.depth.target->depth_msaa.rows == 0);
}

TEST_CASE("with the switch on the 2x render targets of the picture's sizes are made at the start too") {
    Msaa msaa("1");
    Rig rig;
    CHECK(fake_gxm::target_scenes(960, 544, true) == 4);
    CHECK(fake_gxm::target_scenes(768, 580, true) == 4);
    CHECK(fake_gxm::target_scenes(192, 145, true) == 0);
    CHECK(fake_gxm::target_scenes(960, 544) == 4);   // the scenes without the game's depth are not multisampled
}

TEST_CASE("the 2x depth surface lies over the same memory, laid out for two samples a pixel") {
    Msaa msaa("1");
    Rig rig;
    fake_gxm::clear_log();
    gpu::Texture depth;
    rig.create_target(depth, 640, 480, gpu::FORMAT_DEPTH);
    const Lines made = fake_gxm::lines("depth_surface ");
    REQUIRE(made.size() == 2);
    const std::string memory = made[0].substr(made[0].rfind(' ') + 1);
    CHECK(made[1] == "depth_surface d3 640x480 " + memory + " 2x");
}

TEST_CASE("the picture's scene takes the 2x target, the downscale, the 2x depth surface and 2x programs only") {
    Msaa msaa("1");
    Rig rig;
    Picture main(rig);
    rig.clear_colour(main.colour);
    rig.clear_depth(main.depth);
    rig.submit(rig.draw(&main.colour, &main.depth));
    CHECK(scene_lines() == Lines{"depth_set d3 load=0 store=1 z=0 s=0", "colour_scale c1 msaa",
                                 "begin_scene 640x480 colour=c1 depth=d3 sync=none msaa"});
    CHECK(fragment_programs() == Lines{"fprog f9:2x", "fprog f101:2x"});   // the clear quad's and the draw's
    // A clear inside the open scene is a quad of it: 2x as well.
    fake_gxm::clear_log();
    rig.clear_depth(main.depth);
    CHECK(fragment_programs() == Lines{"fprog f9:m15:2x"});
}

TEST_CASE("the scenes without the game's depth and those of small targets are not multisampled") {
    Msaa msaa("1");
    Rig rig;
    Picture main(rig);
    gpu::Texture shadow, shadow_depth;
    rig.create_target(shadow, 192, 145);                              // c2
    rig.create_target(shadow_depth, 192, 145, gpu::FORMAT_DEPTH);     // d4, no 2x one
    fake_gxm::clear_log();
    rig.submit(rig.draw(&shadow, &shadow_depth));
    rig.submit(rig.draw(&main.colour, nullptr));
    CHECK(scene_lines() == Lines{"depth_set d4 load=0 store=1 z=0 s=0",
                                 "begin_scene 192x145 colour=c2 depth=d4 sync=none",
                                 "depth_set d1 load=0 store=0 z=0 s=0",
                                 "begin_scene 640x480 colour=c1 depth=d1 sync=none"});
    CHECK_FALSE(multisampled_anywhere());
}

TEST_CASE("a picture drawn straight into a display buffer is downscaled there, and the next use of that buffer is not") {
    Msaa msaa(nullptr, "JET2_GXM_MSAA");   // on for the first frames
    Rig rig;
    gpu::Texture colour, depth;
    rig.create_target(colour, 960, 544);
    rig.create_target(depth, 960, 544, gpu::FORMAT_DEPTH);
    const auto frame = [&] {
        rig.clear_colour(colour);
        rig.clear_depth(depth);
        rig.submit(rig.draw(&colour, &depth));
        rig.end_frame(colour, 960, 544);
    };
    frame();   // frame 0 finds the picture; from frame 1 it is drawn into the display buffer
    fake_gxm::clear_log();
    frame();
    CHECK(fake_gxm::lines("colour_scale") == Lines{"colour_scale c101 msaa"});
    CHECK(fake_gxm::lines("begin_scene ") ==
          Lines{"begin_scene 960x544 colour=c101 depth=d3 sync=sync1 msaa"});
    frame();   // display buffer 2
    frame();   // display buffer 0
    msaa.turn();
    frame();   // the switch is read at the frame's start, here at the end of this one
    fake_gxm::clear_log();
    frame();   // single-sampled, into a display buffer that a 2x scene left downscaled
    CHECK(fake_gxm::lines("colour_scale") == Lines{"colour_scale c102 none"});
    CHECK(fake_gxm::lines("begin_scene ") ==
          Lines{"begin_scene 960x544 colour=c102 depth=d2 sync=sync2"});
    CHECK_FALSE(multisampled_anywhere());
}

TEST_CASE("a switch turned within a frame changes the next one, not the one running") {
    Msaa msaa(nullptr, "JET2_GXM_MSAA");
    Rig rig;
    Picture main(rig);
    gpu::Texture other;
    rig.create_target(other, 640, 480);   // c2
    rig.submit(rig.draw(&main.colour, &main.depth));
    msaa.turn();
    fake_gxm::clear_log();
    rig.submit(rig.draw(&other, &main.depth));
    CHECK(fake_gxm::lines("begin_scene ") == Lines{"begin_scene 640x480 colour=c2 depth=d3 sync=none msaa"});
    rig.end_frame(other, 640, 480);
    fake_gxm::clear_log();
    rig.submit(rig.draw(&main.colour, &main.depth));
    CHECK(fake_gxm::lines("begin_scene ") == Lines{"begin_scene 640x480 colour=c1 depth=d2 sync=none"});
    CHECK(fragment_programs() == Lines{"fprog f101"});
}

TEST_CASE("a depth buffer stored with one sample a pixel is not loaded with two, nor the other way round") {
    Msaa msaa(nullptr, "JET2_GXM_MSAA");
    Rig rig;
    Picture main(rig);
    const auto frame = [&] {
        fake_gxm::clear_log();
        rig.submit(rig.draw(&main.colour, &main.depth));   // no clear: it wants what the buffer held
        const Lines set = fake_gxm::lines("depth_set d2"), two = fake_gxm::lines("depth_set d3");
        rig.end_frame(main.colour, 640, 480);
        REQUIRE(set.size() + two.size() == 1);
        return set.empty() ? two[0] : set[0];
    };
    CHECK(frame() == "depth_set d3 load=0 store=1 z=0 s=0");
    CHECK(frame() == "depth_set d3 load=1 store=1 z=0 s=0");   // the same mode: loaded, as today
    msaa.turn();
    CHECK(frame() == "depth_set d3 load=1 store=1 z=0 s=0");   // the switch is read at the next frame's start
    CHECK(frame() == "depth_set d2 load=0 store=1 z=0 s=0");
    CHECK(frame() == "depth_set d2 load=1 store=1 z=0 s=0");
    msaa.turn();
    CHECK(frame() == "depth_set d2 load=1 store=1 z=0 s=0");
    CHECK(frame() == "depth_set d3 load=0 store=1 z=0 s=0");
    CHECK(frame() == "depth_set d3 load=1 store=1 z=0 s=0");
}

TEST_CASE("the scene log says which scenes were multisampled") {
    Msaa msaa("1");
    Rig rig;
    CHECK(rig.sink_lines.size() >= 1);
    size_t made = 0;
    for (const std::string& line : rig.sink_lines) made += line.find("(2x msaa)") != std::string::npos;
    CHECK(made == 2);   // 960x544 and 768x580
}
