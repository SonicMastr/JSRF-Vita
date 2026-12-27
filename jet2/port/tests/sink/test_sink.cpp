// gxm_sink.h: record streams played through the real Player into the sink, with the exact libgxm calls expected.
//
// Numbering in the logs: the sink's white textures are t1 (2D) and t2 (cube), its scratch depth buffer is d1; display
// buffers are c100 to c102 with sync0 to sync2. Targets and textures are numbered in the order they are made.
#include <doctest.h>

#include <cstdlib>
#include <thread>

#include "alpha.h"
#include "pass_type.h"
#include "sink_rig.h"

using namespace jet2::gxm;
using sink_test::Rig;

namespace {

using Lines = std::vector<std::string>;

struct MainTargets {
    gpu::Texture colour, depth;
    explicit MainTargets(Rig& rig) {
        rig.create_target(colour, 640, 480);                       // c1, t3
        rig.create_target(depth, 640, 480, gpu::FORMAT_DEPTH);     // d2
        fake_gxm::clear_log();
    }
};

Lines scene_lines() {
    Lines out;
    for (const std::string& line : Rig::normalized())
        if (line.rfind("begin_scene", 0) == 0 || line.rfind("end_scene", 0) == 0 || line.rfind("depth_set", 0) == 0)
            out.push_back(line);
    return out;
}

}  // namespace

TEST_CASE("init makes the white textures and a depth buffer for scenes without one") {
    Rig rig;
    const Lines log = Rig::normalized();
    CHECK(fake_gxm::lines("texture_init t1 1x1").size() == 1);
    CHECK(fake_gxm::lines("texture_init t2 8x8").size() == 1);
    CHECK(fake_gxm::lines("depth_surface d1 960x544").size() == 1);
}

TEST_CASE("init makes the render targets of the screen and of a boost's pictures: a boost's first frame makes none") {
    Rig rig;
    CHECK(fake_gxm::target_scenes(960, 544) == 4);
    CHECK(fake_gxm::target_scenes(768, 580) == 4);
    CHECK(fake_gxm::target_scenes(192, 145) == 4);
}

TEST_CASE("targets are made from their records") {
    Rig rig;
    fake_gxm::clear_log();
    gpu::Texture colour, depth;
    rig.create_target(colour, 640, 480);
    rig.create_target(depth, 640, 480, gpu::FORMAT_DEPTH);
    const Lines log = fake_gxm::log();
    REQUIRE(log.size() == 3);
    CHECK(log[0].rfind("colour_surface c1 640x480 gxm-targets+", 0) == 0);
    CHECK(log[1].rfind("texture_init_target t3 640x480 gxm-targets+", 0) == 0);
    CHECK(log[2].rfind("depth_surface d2 640x480 gxm-targets+", 0) == 0);
}

TEST_CASE("the first draw of a frame: background depth clear, a colour clear quad, then the draw") {
    Rig rig;
    MainTargets main(rig);
    rig.clear_colour(main.colour);
    rig.clear_depth(main.depth);
    CHECK(fake_gxm::log().empty());   // no scene is open: the clears wait

    rig.submit(rig.draw(&main.colour, &main.depth));
    CHECK(Rig::normalized() ==
          Lines{"depth_set d2 load=0 store=1 z=0 s=0", "begin_scene 640x480 colour=c1 depth=d2 sync=none",
                "two_sided 0", "w_clamp 1",
                // the colour clear: the fallback programs on an oversized quad, depth and stencil untouched
                "clip none", "depth_func 7", "depth_write 0", "stencil func=7 ops=0,0,0 masks=0,0", "stencil_ref 0",
                "cull 0", "polygon 0", "depth_bias 0 0", "viewport 320 320 240 -240 0 1", "vprog v1/32/u16",
                "fprog f9", "fragment_enable 1", "stream 0 sink", "vubo 0 sink", "fubo 0 sink",
                "tex 0 t1 filter=0/0/0 addr=2,2 bias=31 mips=1", "draw prim=0c000000 u16 sink n=4",
                // the draw: only what differs from the clear
                "depth_func 6", "depth_write 1", "cull 2", "vprog v100/32/u16", "fprog f101",
                "stream 0 slot0+112", "vubo 0 slot0+0", "fubo 0 slot0+64", "draw prim=00000000 u16 slot0+208 n=3"});
}

TEST_CASE("a repeated draw sets only the new vertex address; a state change sets its own calls") {
    Rig rig;
    MainTargets main(rig);
    rig.generation = 1;   // the constants do not change: the device's blocks are used again
    rig.submit(rig.draw(&main.colour, &main.depth));
    fake_gxm::clear_log();
    rig.submit(rig.draw(&main.colour, &main.depth));
    CHECK(Rig::normalized() == Lines{"stream 0 slot0+224", "draw prim=00000000 u16 slot0+320 n=3"});

    fake_gxm::clear_log();
    gpu::Draw d = rig.draw(&main.colour, &main.depth);
    d.state.cull = gpu::CULL_NONE;
    d.state.blendEnable = 1;
    d.state.srcColour = gpu::BLEND_SRC_ALPHA;
    d.state.dstColour = gpu::BLEND_INV_SRC_ALPHA;
    rig.submit(d);
    CHECK(Rig::normalized() ==
          Lines{"cull 0", "fprog f101:m15", "stream 0 slot0+336", "draw prim=00000000 u16 slot0+432 n=3"});
}

TEST_CASE("a new target ends the scene; coming back loads the depth that was stored") {
    Rig rig;
    MainTargets main(rig);
    gpu::Texture small;
    rig.create_target(small, 256, 256);   // c2
    fake_gxm::clear_log();

    rig.submit(rig.draw(&main.colour, &main.depth));
    rig.submit(rig.draw(&small, nullptr));
    rig.submit(rig.draw(&main.colour, nullptr));   // no depth buffer: joins nothing here, the scene is the small one
    rig.submit(rig.draw(&main.colour, &main.depth));
    CHECK(scene_lines() == Lines{"depth_set d2 load=0 store=1 z=0 s=0",
                                 "begin_scene 640x480 colour=c1 depth=d2 sync=none", "end_scene -",
                                 "depth_set d1 load=0 store=0 z=0 s=0",
                                 "begin_scene 256x256 colour=c2 depth=d1 sync=none", "end_scene -",
                                 "depth_set d1 load=0 store=0 z=0 s=0",
                                 "begin_scene 640x480 colour=c1 depth=d1 sync=none", "end_scene -",
                                 "depth_set d2 load=1 store=1 z=0 s=0",
                                 "begin_scene 640x480 colour=c1 depth=d2 sync=none"});
}

TEST_CASE("the spare depth buffer only grows, in both directions") {
    // Two targets without a depth buffer that do not contain each other: a buffer that only took the new request and
    // the screen would be made again at every change between them, and every old one stays mapped.
    Rig rig;
    gpu::Texture wide, tall;
    rig.create_target(wide, 1024, 256);
    rig.create_target(tall, 512, 1024);
    fake_gxm::clear_log();
    for (int use = 0; use < 3; use++) {
        rig.submit(rig.draw(&wide, nullptr));
        rig.submit(rig.draw(&tall, nullptr));
    }
    CHECK(fake_gxm::lines("depth_surface").size() == 2);
    CHECK(fake_gxm::lines("depth_surface d3 1024x1024").size() == 1);
}

TEST_CASE("a draw without depth joins the scene that has one, with the depth test off") {
    Rig rig;
    MainTargets main(rig);
    rig.submit(rig.draw(&main.colour, &main.depth));
    fake_gxm::clear_log();
    rig.submit(rig.draw(&main.colour, nullptr));
    CHECK(scene_lines().empty());
    CHECK(fake_gxm::lines("depth_func") == Lines{"depth_func 7"});
    CHECK(fake_gxm::lines("depth_write") == Lines{"depth_write 0"});
}

TEST_CASE("a depth buffer smaller than the colour target is left out and counted, in one scene") {
    Rig rig;
    MainTargets main(rig);
    gpu::Texture small;
    rig.create_target(small, 256, 256, gpu::FORMAT_DEPTH);
    rig.submit(rig.draw(&main.colour, &small));
    rig.submit(rig.draw(&main.colour, &small));
    CHECK(fake_gxm::lines("begin_scene") == Lines{"begin_scene 640x480 colour=c1 depth=d1 sync=none"});
    CHECK(fake_gxm::lines("depth_func") == Lines{"depth_func 7"});   // the test is off, set once
    CHECK(rig.sink->stats().gaps.of(Gap::kSmallDepth) == 2);
}

TEST_CASE("a clear of the open target is a quad inside the scene; a clear of another waits for its scene") {
    Rig rig;
    MainTargets main(rig);
    gpu::Texture other;
    rig.create_target(other, 256, 256);
    rig.submit(rig.draw(&main.colour, &main.depth));
    fake_gxm::clear_log();

    rig.clear_colour(other);
    CHECK(fake_gxm::log().empty());

    rig.recorder.clear_depth(&main.depth, true, false, 0.5f, 0);
    rig.play();
    CHECK(scene_lines().empty());
    CHECK(fake_gxm::lines("depth_func") == Lines{"depth_func 7"});
    CHECK(fake_gxm::lines("depth_write") == Lines{});   // already writing
    CHECK(fake_gxm::lines("fprog") == Lines{"fprog f9:m15"});   // colour is kept: blend ZERO/ONE
    CHECK(fake_gxm::lines("fragment_enable") == Lines{"fragment_enable 0"});   // and the program does not run
    CHECK(fake_gxm::lines("draw").size() == 1);
}

TEST_CASE("clear rectangles are quads of their own, clamped to the target") {
    Rig rig;
    MainTargets main(rig);
    const float red[4] = {1, 0, 0, 1};
    const RECT rects[2] = {{0, 0, 32, 32}, {600, 400, 900, 900}};
    rig.recorder.clear_colour(&main.colour, red, rects, 2);
    rig.play();
    CHECK(fake_gxm::lines("begin_scene").size() == 1);
    CHECK(fake_gxm::lines("draw").size() == 2);
}

TEST_CASE("sampling a target with a pending clear draws the clear in a scene of its own first") {
    Rig rig;
    MainTargets main(rig);
    gpu::Texture shadow;
    rig.create_target(shadow, 256, 256);   // c2, t4
    rig.clear_colour(shadow);
    fake_gxm::clear_log();

    gpu::Draw d = rig.draw(&main.colour, &main.depth);
    d.textures[0] = &shadow;
    d.samplers[0].minLinear = d.samplers[0].magLinear = 1;
    rig.submit(d);
    CHECK(fake_gxm::lines("begin_scene") == Lines{"begin_scene 256x256 colour=c2 depth=d1 sync=none",
                                                  "begin_scene 640x480 colour=c1 depth=d2 sync=none"});
    CHECK(fake_gxm::lines("tex 0 t4").size() == 1);
    CHECK(fake_gxm::lines("tex 0 t4")[0] == "tex 0 t4 filter=1/1/0 addr=0,0 bias=31 mips=1");
}

TEST_CASE("a copy samples the source in a scene on the destination") {
    Rig rig;
    MainTargets main(rig);
    gpu::Texture front;
    rig.create_target(front, 640, 480);   // c2, t4
    rig.submit(rig.draw(&main.colour, &main.depth));
    fake_gxm::clear_log();

    rig.recorder.copy(&front, &main.colour);
    rig.play();
    CHECK(scene_lines() == Lines{"end_scene -", "depth_set d1 load=0 store=0 z=0 s=0",
                                 "begin_scene 640x480 colour=c2 depth=d1 sync=none"});
    CHECK(fake_gxm::lines("tex 0 t3") == Lines{"tex 0 t3 filter=0/0/0 addr=2,2 bias=31 mips=1"});
    CHECK(fake_gxm::lines("vprog") == Lines{"vprog v2/32/u16"});
    CHECK(fake_gxm::lines("draw").size() == 1);
}

TEST_CASE("a picture of another size fills the screen as far as its shape lets it, in the middle") {
    const PictureRect whole = picture_rect(960, 544);
    CHECK(whole.covers_display);
    CHECK((whole.x0 == 0 && whole.y0 == 0 && whole.x1 == 960 && whole.y1 == 544));
    const PictureRect four_thirds = picture_rect(640, 480);   // 725 wide at the screen's height
    CHECK_FALSE(four_thirds.covers_display);
    CHECK((four_thirds.x0 == 117 && four_thirds.y0 == 0 && four_thirds.x1 == 842 && four_thirds.y1 == 544));
    const PictureRect wide = picture_rect(480, 200);
    CHECK((wide.x0 == 0 && wide.y0 == 72 && wide.x1 == 960 && wide.y1 == 472));
    CHECK(picture_rect(480, 272).covers_display);
    const PictureRect larger = picture_rect(1280, 960);
    CHECK((larger.x0 == 117 && larger.y0 == 0 && larger.x1 == 842 && larger.y1 == 544));
    const PictureRect none = picture_rect(0, 0);
    CHECK_FALSE(none.covers_display);
}

TEST_CASE("sizes tried one after another never run out of render targets") {
    // the settings menu's resolutions and render scales, each with the two pictures of a boost, are more sizes than the
    // cache holds
    Rig rig;
    fake_gxm::set_target_limit(4);
    gpu::Texture targets[6];
    for (uint32_t i = 0; i < 6; ++i) {
        rig.create_target(targets[i], 128 + 64 * i, 128);
        rig.clear_colour(targets[i]);
        rig.end_frame(targets[i], 960, 544);
    }
    CHECK(rig.sink->stats().errors == 0);
    CHECK(fake_gxm::lines("begin_scene 448x128").size() == 1);
    // the GPU is idle before the old ones go
    CHECK(fake_gxm::lines("render_targets_destroyed").size() == fake_gxm::lines("finish").size());
    CHECK(fake_gxm::lines("render_targets_destroyed").size() >= 1);
}

TEST_CASE("EndFrame draws the picture into the middle of the display buffer and Present queues it") {
    Rig rig;
    MainTargets main(rig);
    rig.submit(rig.draw(&main.colour, &main.depth));
    fake_gxm::clear_log();

    rig.recorder.end_frame(&main.colour, 640, 480);
    rig.play();
    CHECK(scene_lines() == Lines{"end_scene -", "depth_set d1 load=0 store=0 z=0 s=0",
                                 "begin_scene 960x544 colour=c100 depth=d1 sync=sync0",
                                 "end_scene - fragment=1"});
    CHECK(fake_gxm::lines("draw").size() == 2);   // black around, then the picture
    CHECK(fake_gxm::lines("tex 0 t3").size() == 1);
    CHECK(fake_gxm::lines("heartbeat") == Lines{"heartbeat c100 sync0"});
    CHECK(fake_gxm::lines("queue").empty());

    fake_gxm::clear_log();
    rig.recorder.present();
    rig.play();
    CHECK(fake_gxm::log() == Lines{"queue sync2 sync0 display0+0 vsync=1"});
}

TEST_CASE("the screen's target holds a frame's scenes also when the first frame shown draws nothing on the back buffer") {
    // The cache keeps a target's scene count from its first use (RenderTargetCache::get), and the display scene
    // may be that first use: a later frame draws the back buffer straight into the display buffer in up to four.
    Rig rig;
    gpu::Texture back;
    rig.create_target(back, 960, 544);
    rig.end_frame(back, 960, 544);
    CHECK(fake_gxm::target_scenes(960, 544) == GxmSink::kScenesPerTarget);
}

TEST_CASE("the display buffers take turns, vsync follows SetVSync, and a full screen picture needs no border") {
    Rig rig;
    gpu::Texture back;
    rig.create_target(back, 960, 544);
    rig.end_frame(back, 960, 544);
    CHECK(fake_gxm::lines("draw").size() == 1);
    rig.recorder.set_vsync(false);
    fake_gxm::clear_log();
    rig.end_frame(back, 960, 544);
    CHECK(fake_gxm::lines("queue") == Lines{"queue sync0 sync1 display1+0 vsync=0"});
    CHECK(fake_gxm::lines("begin_scene") == Lines{"begin_scene 960x544 colour=c101 depth=d1 sync=sync1"});
}

TEST_CASE("Present waits for frame N-2 and completes finished frames in the device's counter") {
    Rig rig;
    gpu::Texture back;
    rig.create_target(back, 640, 480);
    rig.end_frame(back, 640, 480);
    rig.end_frame(back, 640, 480);
    CHECK(rig.progress.completed() == kNoFrameCompleted);
    fake_gxm::clear_log();
    rig.end_frame(back, 640, 480);   // frame 2: waits for frame 0
    CHECK(fake_gxm::lines("wait") == Lines{"wait 1"});
    CHECK(rig.progress.completed() == 0);

    fake_gxm::set_gpu_done(&rig.words[1], 2);   // frame 1 done early
    fake_gxm::clear_log();
    rig.end_frame(back, 640, 480);   // frame 3: waits for frame 1, which is already done
    CHECK(fake_gxm::lines("wait").empty());
    CHECK(rig.progress.completed() == 1);
}

TEST_CASE("with an empty ring the thread naps while the GPU has a presented frame, then sleeps") {
    Rig rig;
    gpu::Texture back;
    rig.create_target(back, 640, 480);
    CHECK(render_turn(*rig.player, *rig.sink) == Turn::Sleep);   // nothing presented
    rig.end_frame(back, 640, 480);
    CHECK(render_turn(*rig.player, *rig.sink) == Turn::Nap);
    CHECK(rig.progress.completed() == kNoFrameCompleted);
    fake_gxm::set_gpu_done(&rig.words[0], 1);
    CHECK(render_turn(*rig.player, *rig.sink) == Turn::Sleep);
    CHECK(rig.progress.completed() == 0);
}

// The device waits for a presented frame before it writes that frame's slot again, and records nothing meanwhile: a
// render thread that slept on the ring here would never wake, and this test would hang.
TEST_CASE("a device waiting for the GPU with nothing more to record is told of the frame") {
    Rig rig;
    gpu::Texture back;
    rig.create_target(back, 640, 480);
    std::thread device([&] {
        rig.recorder.end_frame(&back, 640, 480);
        rig.recorder.present();
        rig.progress.wait_until(0);
        rig.recorder.shutdown();
    });
    render_loop(*rig.player, rig.ring, *rig.sink, [](void* context) {
        fake_gxm::set_gpu_done(&static_cast<Rig*>(context)->words[0], 1);
    }, &rig);
    device.join();
    CHECK(rig.progress.completed() == 0);
    CHECK(fake_gxm::lines("wait").empty());   // it never blocked on the notification
}

TEST_CASE("a released texture's entry goes with the record: the device may then free the object") {
    Rig rig;
    MainTargets main(rig);
    gpu::Texture picture;
    rig.create_texture(picture, 16, 16);
    CHECK(rig.staging.live() == 0);
    const size_t live = rig.sink->live_textures();

    gpu::Draw d = rig.draw(&main.colour, &main.depth);
    d.textures[0] = &picture;
    rig.submit(d);
    CHECK(fake_gxm::lines("tex 0 t4").size() == 1);
    rig.recorder.release_texture(&picture);
    rig.play();
    CHECK(rig.sink->live_textures() == live - 1);
    CHECK(picture.render == nullptr);
}

TEST_CASE("a draw waits once for a texture the resource worker has not filled") {
    Rig rig;
    MainTargets main(rig);
    rig.worker.defer = true;
    gpu::Texture picture;
    rig.create_texture(picture, 16, 16);
    gpu::Draw d = rig.draw(&main.colour, &main.depth);
    d.textures[0] = &picture;
    rig.submit(d);
    rig.submit(d);
    CHECK(rig.worker.waits == 1);
}

TEST_CASE("the device's constant blocks are bound where they are, zero past the game's constants") {
    Rig rig;
    MainTargets main(rig);
    gpu::Draw d = rig.draw(&main.colour, &main.depth);
    d.vertexConstantBytes = 32;   // the program reads 64
    d.pixelConstants = nullptr;
    d.pixelConstantBytes = 0;
    rig.submit(d);
    const Lines vertex = fake_gxm::lines("vubo");
    const Lines pixel = fake_gxm::lines("fubo");
    REQUIRE(vertex.size() == 1);
    REQUIRE(pixel.size() == 1);
    const uint8_t* block = rig.sink_pointer(vertex[0]);
    CHECK(std::memcmp(block, rig.vertex_constants, 32) == 0);
    for (int i = 32; i < 64; ++i) CHECK(block[i] == 0);
    const uint8_t* zeros = rig.sink_pointer(pixel[0]);
    for (int i = 0; i < 48; ++i) CHECK(zeros[i] == 0);
}

TEST_CASE("a draw the device found free of blur takes the program without the taps") {
    Rig rig;
    MainTargets main(rig);
    rig.submit(rig.draw(&main.colour, &main.depth));
    fake_gxm::clear_log();
    rig.submit(rig.draw(&main.colour, &main.depth), true);
    CHECK(fake_gxm::lines("fprog") == Lines{"fprog f102"});
}

TEST_CASE("the frame compare's second drawing takes the reference bank's programs") {
    bank_image::Program changed = sink_test::game_pixel();
    changed.tag = 111;
    Rig rig({sink_test::game_vertex(), changed, sink_test::game_pixel_noblur()});
    MainTargets main(rig);
    rig.submit(rig.draw(&main.colour, &main.depth));
    fake_gxm::clear_log();
    rig.sink->use_reference_programs(true);
    rig.submit(rig.draw(&main.colour, &main.depth));
    CHECK(fake_gxm::lines("fprog") == Lines{"fprog f111"});
}

// Two pictures that match prove nothing unless the second one was drawn with other programs: the sink says how many of
// its draws were.
TEST_CASE("the frame compare says how many draws of the second drawing had another program") {
    bank_image::Program changed = sink_test::game_pixel();
    changed.tag = 111;
    Rig rig({sink_test::game_vertex(), changed, sink_test::game_pixel_noblur()});
    MainTargets main(rig);
    rig.sink->use_reference_programs(true);
    rig.submit(rig.draw(&main.colour, &main.depth));
    rig.submit(rig.draw(&main.colour, &main.depth));
    rig.sink->use_reference_programs(false);
    CHECK(rig.sink_lines.back() == "gxm: frame compare: 2 of 2 draws had another program in the reference bank");

    Rig same({sink_test::game_vertex(), sink_test::game_pixel(), sink_test::game_pixel_noblur()});
    MainTargets same_main(same);
    same.sink->use_reference_programs(true);
    same.submit(same.draw(&same_main.colour, &same_main.depth));
    same.sink->use_reference_programs(false);
    CHECK(same.sink_lines.back() == "gxm: frame compare: 0 of 1 draws had another program in the reference bank");
}

TEST_CASE("a draw takes the vertex program written for what its pixel program reads") {
    Rig rig({}, true);
    MainTargets main(rig);
    rig.submit(rig.draw(&main.colour, &main.depth));
    CHECK(fake_gxm::lines("vprog") == Lines{"vprog v104/32/u16"});
}

// The second drawing of a compared frame shows the whole programs against the trimmed ones, with any reference bank,
// the main one itself included.
TEST_CASE("the frame compare's second drawing takes the whole vertex programs") {
    Rig rig({}, true);
    MainTargets main(rig);
    rig.submit(rig.draw(&main.colour, &main.depth));
    fake_gxm::clear_log();
    rig.sink->use_reference_programs(true);
    rig.submit(rig.draw(&main.colour, &main.depth));
    CHECK(fake_gxm::lines("vprog") == Lines{"vprog v100/32/u16"});
    rig.sink->use_reference_programs(false);
    CHECK(rig.sink_lines.back() == "gxm: frame compare: 1 of 1 draws had another program in the reference bank");
    CHECK(rig.log.wants() == 0);
}

TEST_CASE("the census counts the draws whose vertex program was trimmed, and their vertices") {
    Rig rig({}, true);
    MainTargets main(rig);
    fake_gxm::advance_time(6000000);   // a frame is counted every five seconds: the next one is
    rig.end_frame(main.colour, 640, 480);
    rig.submit(rig.draw(&main.colour, &main.depth));
    rig.end_frame(main.colour, 640, 480);
    std::string census;
    for (const std::string& line : rig.sink_lines)
        if (line.rfind("gxm census of frame", 0) == 0) census = line;
    CHECK(census.find("; vertex outputs trimmed 1 draws, 3 vertices") != std::string::npos);
}

TEST_CASE("no frame is counted without JET2_GXM_CENSUS") {
    Rig rig({}, false, false);
    MainTargets main(rig);
    for (int frame = 0; frame < 3; ++frame) {
        fake_gxm::advance_time(6000000);
        rig.submit(rig.draw(&main.colour, &main.depth));
        rig.end_frame(main.colour, 640, 480);
    }
    for (const std::string& line : rig.sink_lines) CHECK(line.rfind("gxm census", 0) != 0);
}

TEST_CASE("the census says how many draws only the region they read drew without blending") {
    Rig rig({}, true);
    MainTargets main(rig);
    fake_gxm::advance_time(6000000);   // a frame is counted every five seconds: the next one is
    rig.end_frame(main.colour, 640, 480);
    gpu::Draw d = rig.draw(&main.colour, &main.depth);
    d.state.blendEnable = 1;
    rig.blend_off_by_region = true;
    rig.submit(d, false, true);
    rig.blend_off_by_region = false;
    rig.submit(d, false, true);
    rig.end_frame(main.colour, 640, 480);
    std::string census;
    for (const std::string& line : rig.sink_lines)
        if (line.rfind("gxm census of frame", 0) == 0) census = line;
    CHECK(census.find("; blending turned off 2/6 indices (1 by region);") != std::string::npos);
}

TEST_CASE("the census says how many kept geometries hold triangle cells, and their bytes") {
    Rig rig({}, true);
    MainTargets main(rig);
    rig.recorder.set_cells_held(1, 68);   // the device's counts (gpu_gxm.cpp), sent with each frame's end
    // the alpha test line of the census of a frame with one draw
    const auto counted = [&] {
        fake_gxm::advance_time(6000000);   // a frame is counted every five seconds: the next one is
        rig.end_frame(main.colour, 640, 480);
        rig.sink_lines.clear();
        rig.submit(rig.draw(&main.colour, &main.depth));
        rig.end_frame(main.colour, 640, 480);
        for (const std::string& line : rig.sink_lines)
            if (line.rfind("gxm census alpha test", 0) == 0) return line;
        return std::string();
    };
    CHECK(counted().find("; triangle cells held by 1 geometries, 68 bytes") != std::string::npos);
    rig.recorder.set_cells_held(0, 0);
    CHECK(counted().find("; triangle cells held by 0 geometries, 0 bytes") != std::string::npos);
}

TEST_CASE("the census describes a texture by what the device told of its scan") {
    Rig rig({}, true);
    MainTargets main(rig);
    jet2::gxm::TextureFacts facts;
    facts.has_grid = 1;
    facts.zero_first = 3;
    facts.texels_first = 16;
    std::memset(facts.grid.smallest, 0x5A, sizeof facts.grid.smallest);
    gpu::Texture texture;
    rig.create_texture(texture, 64, 64);
    rig.recorder.texture_scanned(&texture, facts);
    rig.play();
    fake_gxm::advance_time(6000000);
    rig.end_frame(main.colour, 640, 480);
    rig.sink_lines.clear();
    gpu::Draw d = rig.draw(&main.colour, &main.depth);
    d.textures[0] = &texture;
    rig.pixel_shader.formula.texture[0] = 1;
    rig.alpha = static_cast<uint8_t>(jet2::gxm::AlphaDecision::kKeptTexture);
    rig.submit(d);
    rig.end_frame(main.colour, 640, 480);
    bool described = false, grid = false;
    for (const std::string& line : rig.sink_lines) {
        described = described || line.find("alpha 0 texels level 0 3/16 (18.75%)") != std::string::npos;
        grid = grid || line.rfind("gxm census   grid row  0: 5a 5a 5a", 0) == 0;
    }
    CHECK(described);
    CHECK(grid);
}

TEST_CASE("a draw the device found free of blur and of scale takes the program without either") {
    Rig rig;
    MainTargets main(rig);
    rig.submit(rig.draw(&main.colour, &main.depth));
    fake_gxm::clear_log();
    rig.submit(rig.draw(&main.colour, &main.depth), true, false, true);
    CHECK(fake_gxm::lines("fprog") == Lines{"fprog f103"});
}

TEST_CASE("a kept line strip is drawn as the lines of its indices") {
    Rig rig;
    MainTargets main(rig);
    gpu::Geometry strip;
    float vertices[32] = {};
    const uint32_t indices[4] = {0, 1, 2, 3};
    rig.create_geometry(strip, vertices, 4, indices, 4);
    CHECK(rig.staging.live() == 0);
    gpu::Draw d = rig.draw(&main.colour, &main.depth);
    d.geometry = &strip;
    d.vertices = nullptr;
    d.indices = nullptr;
    d.indexCount = 0;
    d.state.topology = gpu::TOPOLOGY_LINE_STRIP;
    fake_gxm::clear_log();
    rig.submit(d);
    CHECK(fake_gxm::lines("stream")[0].rfind("stream 0 gxm-geometry+", 0) == 0);
    CHECK(fake_gxm::lines("polygon") == Lines{"polygon 8000"});
    const Lines draws = fake_gxm::lines("draw");
    REQUIRE(draws.size() == 1);
    CHECK(Rig::normalized().back() == "draw prim=04000000 u16 sink n=6");
    const uint16_t* lines = reinterpret_cast<const uint16_t*>(rig.sink_pointer(draws[0]));
    const uint16_t expected[6] = {0, 1, 1, 2, 2, 3};
    CHECK(std::memcmp(lines, expected, sizeof expected) == 0);
}

TEST_CASE("kept geometry is drawn with its own indices and its own stride") {
    Rig rig;
    MainTargets main(rig);
    gpu::Geometry quad;
    float vertices[32] = {};
    const uint32_t indices[6] = {0, 1, 2, 2, 1, 3};
    rig.create_geometry(quad, vertices, 4, indices, 6);
    gpu::Draw d = rig.draw(&main.colour, &main.depth);
    d.geometry = &quad;
    d.vertices = nullptr;
    d.indices = nullptr;
    d.indexCount = 0;
    d.stride = 0;
    fake_gxm::clear_log();
    rig.submit(d);
    CHECK(fake_gxm::lines("vprog") == Lines{"vprog v100/32/u16"});
    CHECK(fake_gxm::lines("draw")[0].rfind("draw prim=00000000 u16 gxm-geometry+128 n=6", 0) == 0);
}

TEST_CASE("draws that cannot be made are skipped and counted, never silently") {
    Rig rig;
    MainTargets main(rig);
    gpu::Draw d = rig.draw(&main.colour, &main.depth);
    d.state.topology = gpu::TOPOLOGY_POINTS;
    rig.submit(d);
    d = rig.draw(&main.colour, &main.depth);
    d.scissor = RECT{10, 10, 10, 20};
    rig.submit(d);
    gpu::Shader unresolved;   // no program at all (a miss in the bank draws with a fallback program instead)
    d = rig.draw(&main.colour, &main.depth);
    d.vertexShader = &unresolved;
    rig.submit(d);
    rig.submit(rig.draw(&main.depth, nullptr));   // a depth buffer as the colour target
    gpu::Geometry broken;
    float vertices[32] = {};
    const uint32_t indices[3] = {0, 1, 9};
    rig.create_geometry(broken, vertices, 4, indices, 3);
    d = rig.draw(&main.colour, &main.depth);
    d.geometry = &broken;
    rig.submit(d);
    CHECK(fake_gxm::lines("draw").empty());
    const SinkStats& stats = rig.sink->stats();
    CHECK(stats.skipped[static_cast<int>(Skip::kPoints)] == 1);
    CHECK(stats.skipped[static_cast<int>(Skip::kScissor)] == 1);
    CHECK(stats.skipped[static_cast<int>(Skip::kNoShader)] == 1);
    CHECK(stats.skipped[static_cast<int>(Skip::kNoTarget)] == 1);
    CHECK(stats.skipped[static_cast<int>(Skip::kNoGeometry)] == 1);
    CHECK(std::string(skip_name(Skip::kPoints)) == "points");
}

TEST_CASE("Read draws a pending clear, waits for the GPU and returns the pixels") {
    Rig rig;
    gpu::Texture target;
    rig.create_target(target, 16, 8);
    rig.clear_colour(target);
    fake_gxm::clear_log();
    std::vector<uint8_t> pixels;
    uint32_t width = 0, height = 0;
    CHECK(rig.sink->read(&target, pixels, width, height));
    CHECK(width == 16);
    CHECK(height == 8);
    CHECK(pixels.size() == 16 * 8 * 4);
    const Lines log = fake_gxm::log();
    CHECK(fake_gxm::lines("begin_scene").size() == 1);
    CHECK(log.back() == "finish");
}

TEST_CASE("releasing the target of the open scene ends the scene first") {
    Rig rig;
    MainTargets main(rig);
    rig.submit(rig.draw(&main.colour, &main.depth));
    fake_gxm::clear_log();
    rig.recorder.release_texture(&main.depth);
    rig.play();
    CHECK(fake_gxm::lines("end_scene") == Lines{"end_scene -"});
}

TEST_CASE("the frame's scene and draw counts are kept") {
    Rig rig;
    MainTargets main(rig);
    rig.submit(rig.draw(&main.colour, &main.depth));
    rig.submit(rig.draw(&main.colour, &main.depth));
    rig.end_frame(main.colour, 640, 480);
    CHECK(rig.sink->last_frame().draws == 2);
    CHECK(rig.sink->last_frame().scenes == 2);   // the game's and the display's
}

TEST_CASE("a frame's time is split with nothing left over, and sleeping on the ring is not work") {
    Rig rig;
    gpu::Texture back;
    rig.create_target(back, 640, 480);
    rig.end_frame(back, 640, 480);
    rig.sink->add_idle(3);
    rig.end_frame(back, 640, 480);
    const FrameStats& frame = rig.sink->last_frame();
    CHECK(frame.idle_us == 3);
    CHECK(frame.scene_us > 0);
    CHECK(frame.decode_us + frame.idle_us + frame.total_us() == frame.wall_us);
}

TEST_CASE("Shutdown ends the scene and waits for the GPU") {
    Rig rig;
    MainTargets main(rig);
    rig.submit(rig.draw(&main.colour, &main.depth));
    fake_gxm::clear_log();
    rig.sink->shutdown();
    CHECK(fake_gxm::log() == Lines{"end_scene -", "finish"});
}

TEST_CASE("a draw whose blending the device turned off uses the unblended program") {
    Rig rig;
    MainTargets main(rig);
    gpu::Draw d = rig.draw(&main.colour, &main.depth);
    d.state.blendEnable = 1;
    d.state.blendOp = gpu::OP_ADD;
    d.state.srcColour = d.state.srcAlpha = gpu::BLEND_SRC_ALPHA;
    d.state.dstColour = d.state.dstAlpha = gpu::BLEND_INV_SRC_ALPHA;
    const auto fragment = [&rig](const gpu::Draw& draw, bool off) {
        fake_gxm::log().clear();
        rig.submit(draw, false, off);
        for (const std::string& line : fake_gxm::log())
            if (line.find("fprog ") != std::string::npos) return line;
        return std::string("none");
    };
    const std::string blended = fragment(d, false), opaque = fragment(d, true);
    CHECK(blended.find(":m15") != std::string::npos);
    CHECK(opaque != "none");
    CHECK(opaque.find(":m") == std::string::npos);
}

TEST_CASE("a draw whose colour goes nowhere runs without its fragment program") {
    Rig rig;
    MainTargets main(rig);
    gpu::Draw d = rig.draw(&main.colour, &main.depth);
    d.state.writeMask = 0;
    rig.submit(d);
    CHECK(fake_gxm::lines("fragment_enable") == Lines{"fragment_enable 0"});
    fake_gxm::clear_log();
    rig.submit(d);
    CHECK(fake_gxm::lines("fragment_enable").empty());   // the context keeps it
    d.state.writeMask = 15;
    rig.submit(d);
    CHECK(fake_gxm::lines("fragment_enable") == Lines{"fragment_enable 1"});
}

TEST_CASE("a blend that keeps the target as it is runs without its fragment program") {
    Rig rig;
    MainTargets main(rig);
    gpu::Draw d = rig.draw(&main.colour, &main.depth);
    d.state.blendEnable = 1;
    d.state.blendOp = gpu::OP_ADD;
    d.state.srcColour = d.state.srcAlpha = gpu::BLEND_ZERO;
    d.state.dstColour = d.state.dstAlpha = gpu::BLEND_ONE;
    rig.submit(d);
    CHECK(fake_gxm::lines("fragment_enable") == Lines{"fragment_enable 0"});
    fake_gxm::clear_log();
    d.state.srcColour = gpu::BLEND_ONE;
    rig.submit(d);
    CHECK(fake_gxm::lines("fragment_enable") == Lines{"fragment_enable 1"});
}

TEST_CASE("a program that can discard keeps running; without its alpha test it need not") {
    Rig rig;
    MainTargets main(rig);
    gpu::Draw d = rig.draw(&main.colour, &main.depth);
    d.pixelShader = &rig.cut_shader;
    d.state.writeMask = 0;
    rig.submit(d);
    CHECK(fake_gxm::lines("fragment_enable") == Lines{"fragment_enable 1"});   // the discard shapes depth and stencil
    fake_gxm::clear_log();
    rig.alpha = static_cast<uint8_t>(AlphaDecision::kRemovedOpaque);
    rig.submit(d);
    CHECK(fake_gxm::lines("fprog") == Lines{"fprog f106:m15"});
    CHECK(fake_gxm::lines("fragment_enable") == Lines{"fragment_enable 0"});
    // the same for a test removed by the draw's triangles (region.h); the program without it is bound already
    fake_gxm::clear_log();
    rig.alpha = static_cast<uint8_t>(AlphaDecision::kRemovedTriangles);
    rig.submit(d);
    CHECK(fake_gxm::lines("fprog").empty());
    CHECK(fake_gxm::lines("fragment_enable").empty());
}

TEST_CASE("the pass type of a draw is its blending and whether its fragment program can discard") {
    CHECK(pass_type(false, false) == PassType::kOpaque);
    CHECK(pass_type(false, true) == PassType::kOpaqueDiscard);
    CHECK(pass_type(true, false) == PassType::kBlended);
    CHECK(pass_type(true, true) == PassType::kBlendedDiscard);
}

TEST_CASE("the frame check's second drawing runs every fragment program") {
    Rig rig;
    MainTargets main(rig);
    gpu::Draw d = rig.draw(&main.colour, &main.depth);
    d.state.writeMask = 0;
    rig.submit(d);
    rig.sink->keep_alpha_test(true);
    fake_gxm::clear_log();
    rig.submit(d);
    CHECK(fake_gxm::lines("fragment_enable") == Lines{"fragment_enable 1"});
    rig.sink->keep_alpha_test(false);
}

TEST_CASE("a depth-less scene larger than the screen takes main memory for its depth when video memory is full") {
    Rig rig;
    gpu::Texture big;
    rig.create_target(big, 1024, 1024);
    rig.memory.cdram_left = 0;
    fake_gxm::clear_log();
    rig.submit(rig.draw(&big, nullptr));
    CHECK(fake_gxm::lines("begin_scene").size() == 1);
    CHECK(rig.sink->stats().errors == 0);
}

namespace {

// The back buffer at the display's size, as the title's.
struct DisplayTargets {
    gpu::Texture colour, depth;
    explicit DisplayTargets(Rig& rig) {
        rig.create_target(colour, 960, 544);                       // c1, t3
        rig.create_target(depth, 960, 544, gpu::FORMAT_DEPTH);     // d2
        fake_gxm::clear_log();
    }
    // A frame: the back buffer cleared (unless `clear` is false), one draw, the end and the present.
    void frame(Rig& rig, bool clear = true) {
        if (clear) rig.clear_colour(colour);
        rig.submit(rig.draw(&colour, &depth));
        rig.end_frame(colour, 960, 544);
    }
};

}  // namespace

TEST_CASE("a back buffer at the display's size that a frame clears is drawn straight into the display buffer") {
    Rig rig;
    DisplayTargets back(rig);
    back.frame(rig);   // the first frame is copied: the sink has not shown this picture before
    fake_gxm::clear_log();
    back.frame(rig);
    CHECK(fake_gxm::lines("begin_scene") == Lines{"begin_scene 960x544 colour=c101 depth=d2 sync=sync1"});
    CHECK(fake_gxm::lines("end_scene") == Lines{"end_scene - fragment=2"});
    CHECK(fake_gxm::lines("draw").size() == 2);   // the clear and the game's draw, no copy
    CHECK(fake_gxm::lines("heartbeat") == Lines{"heartbeat c101 sync1"});
    CHECK(fake_gxm::lines("queue") == Lines{"queue sync0 sync1 display1+0 vsync=1"});
    CHECK(rig.sink->last_frame().scenes == 1);
}

TEST_CASE("a frame that does not clear the back buffer draws into its memory and gets the last picture first") {
    Rig rig;
    DisplayTargets back(rig);
    back.frame(rig);
    back.frame(rig);   // the picture is in display buffer 1
    fake_gxm::clear_log();
    back.frame(rig, false);
    CHECK(fake_gxm::lines("begin_scene") == Lines{"begin_scene 960x544 colour=c1 depth=d2 sync=none",
                                                  "begin_scene 960x544 colour=c102 depth=d1 sync=sync2"});
    CHECK(fake_gxm::lines("tex 0 t202").size() == 1);   // the picture comes back from display buffer 1
    CHECK(fake_gxm::lines("draw").size() == 3);         // the restore, the game's draw, the copy
    CHECK(rig.sink->last_frame().scenes == 2);
}

TEST_CASE("copies and reads of a back buffer drawn into the display buffer see its pixels") {
    Rig rig;
    DisplayTargets back(rig);
    gpu::Texture copy;
    rig.create_target(copy, 960, 544);   // c2
    back.frame(rig);
    fake_gxm::clear_log();
    rig.clear_colour(back.colour);
    rig.submit(rig.draw(&back.colour, &back.depth));   // in place, display buffer 1
    rig.recorder.copy(&copy, &back.colour);
    rig.play();
    CHECK(fake_gxm::lines("tex 0 t202").size() == 1);
    rig.display_pixels[1][0] = 10;   // red of the first pixel: display buffers are A8B8G8R8
    rig.display_pixels[1][2] = 30;   // blue
    std::vector<uint8_t> pixels;
    uint32_t width = 0, height = 0;
    CHECK(rig.sink->read(&back.colour, pixels, width, height));
    REQUIRE(pixels.size() == 960u * 544u * 4u);
    CHECK(pixels[0] == 30);   // blue, green, red, alpha, as gpu.h Read gives them
    CHECK(pixels[2] == 10);
}

TEST_CASE("showing something else gives the back buffer its pixels back first") {
    Rig rig;
    DisplayTargets back(rig);
    gpu::Texture small;
    rig.create_target(small, 640, 480);   // c2
    back.frame(rig);
    back.frame(rig);
    fake_gxm::clear_log();
    rig.clear_colour(small);
    rig.end_frame(small, 640, 480);
    CHECK(fake_gxm::lines("begin_scene") == Lines{"begin_scene 960x544 colour=c1 depth=d1 sync=none",
                                                  "begin_scene 640x480 colour=c2 depth=d1 sync=none",
                                                  "begin_scene 960x544 colour=c102 depth=d1 sync=sync2"});
    CHECK(fake_gxm::lines("tex 0 t202").size() == 1);
}

TEST_CASE("the frame check's second drawing starts from the same picture as the first") {
    Rig rig;
    DisplayTargets back(rig);
    back.frame(rig);
    back.frame(rig);   // the picture is in display buffer 1
    fake_gxm::clear_log();
    rig.submit(rig.draw(&back.colour, &back.depth));   // no clear: drawn into the back buffer's own memory
    rig.recorder.end_frame(&back.colour, 960, 544);
    rig.play();
    rig.sink->keep_alpha_test(true);
    rig.submit(rig.draw(&back.colour, &back.depth));
    rig.recorder.end_frame(&back.colour, 960, 544);
    rig.play();
    rig.sink->keep_alpha_test(false);
    CHECK(fake_gxm::lines("tex 0 t202").size() == 2);   // both drawings restore from display buffer 1
}

// The second kind of second drawing (ShotCompare::kReferencePrograms) rewinds the same way.
TEST_CASE("the frame compare's second drawing with the reference programs starts from the same picture too") {
    Rig rig;
    DisplayTargets back(rig);
    back.frame(rig);
    back.frame(rig);   // the picture is in display buffer 1
    fake_gxm::clear_log();
    rig.submit(rig.draw(&back.colour, &back.depth));
    rig.recorder.end_frame(&back.colour, 960, 544);
    rig.play();
    rig.sink->use_reference_programs(true);
    rig.submit(rig.draw(&back.colour, &back.depth));
    rig.recorder.end_frame(&back.colour, 960, 544);
    rig.play();
    rig.sink->use_reference_programs(false);
    CHECK(fake_gxm::lines("tex 0 t202").size() == 2);   // both drawings restore from display buffer 1
}

TEST_CASE("a frame that draws nothing on the back buffer copies the picture from the display buffer that holds it") {
    Rig rig;
    DisplayTargets back(rig);
    back.frame(rig);
    back.frame(rig);   // the picture is in display buffer 1
    fake_gxm::clear_log();
    rig.end_frame(back.colour, 960, 544);
    CHECK(fake_gxm::lines("begin_scene") == Lines{"begin_scene 960x544 colour=c102 depth=d1 sync=sync2"});
    CHECK(fake_gxm::lines("tex 0 t202").size() == 1);
    fake_gxm::clear_log();
    rig.end_frame(back.colour, 960, 544);   // the picture is in display buffer 2 now
    CHECK(fake_gxm::lines("begin_scene") == Lines{"begin_scene 960x544 colour=c100 depth=d1 sync=sync0"});
    CHECK(fake_gxm::lines("tex 0 t203").size() == 1);
}

TEST_CASE("the frame's end rides on the last scene of an in-place frame, whatever that scene draws") {
    Rig rig;
    DisplayTargets back(rig);
    gpu::Texture small;
    rig.create_target(small, 256, 256);   // c2
    back.frame(rig);
    fake_gxm::clear_log();
    rig.clear_colour(back.colour);
    rig.submit(rig.draw(&back.colour, &back.depth));
    rig.submit(rig.draw(&small, nullptr));
    rig.end_frame(back.colour, 960, 544);
    CHECK(fake_gxm::lines("begin_scene") == Lines{"begin_scene 960x544 colour=c101 depth=d2 sync=sync1",
                                                  "begin_scene 256x256 colour=c2 depth=d1 sync=none"});
    CHECK(fake_gxm::lines("end_scene") == Lines{"end_scene -", "end_scene - fragment=2"});
    CHECK(rig.sink->last_frame().scenes == 2);
}

TEST_CASE("an in-place frame that ends with no scene open gives its end to an empty scene of the picture") {
    Rig rig;
    DisplayTargets back(rig);
    back.frame(rig);
    fake_gxm::clear_log();
    rig.clear_colour(back.colour);
    rig.submit(rig.draw(&back.colour, &back.depth));
    std::vector<uint8_t> pixels;
    uint32_t width = 0, height = 0;
    CHECK(rig.sink->read(&back.colour, pixels, width, height));   // ends the scene
    fake_gxm::clear_log();
    rig.end_frame(back.colour, 960, 544);
    CHECK(fake_gxm::lines("begin_scene") == Lines{"begin_scene 960x544 colour=c101 depth=d1 sync=sync1"});
    CHECK(fake_gxm::lines("end_scene") == Lines{"end_scene - fragment=2"});
    CHECK(fake_gxm::lines("draw").empty());
    CHECK(rig.sink->last_frame().scenes == 2);
}

TEST_CASE("a released back buffer is forgotten: a new target in its place is not drawn into the display buffer") {
    Rig rig;
    DisplayTargets back(rig);
    back.frame(rig);
    back.frame(rig);   // the picture is in display buffer 1
    rig.recorder.release_texture(&back.colour);
    rig.play();
    gpu::Texture again;                  // its entry takes the released one's address (the allocator's last freed)
    rig.create_target(again, 960, 544);  // c2
    fake_gxm::clear_log();
    rig.clear_colour(again);
    rig.submit(rig.draw(&again, &back.depth));
    rig.end_frame(again, 960, 544);
    CHECK(fake_gxm::lines("begin_scene") == Lines{"begin_scene 960x544 colour=c2 depth=d2 sync=none",
                                                  "begin_scene 960x544 colour=c102 depth=d1 sync=sync2"});
    CHECK(rig.sink->stats().errors == 0);
}

// ---- draws whose every fragment fails the alpha test (alpha.h every_fragment_fails) ----------------------------------

namespace {

constexpr uint8_t kNothing = static_cast<uint8_t>(AlphaDecision::kDrawsNothing);

// A stencil shadow volume as the game draws one: a program whose alpha test discards, blend ZERO/ONE, depth tested and
// not written, the stencil written, one side culled, kept geometry.
gpu::Draw shadow_volume(Rig& rig, gpu::Texture& colour, gpu::Texture& depth, gpu::Geometry* geometry) {
    gpu::Draw d = rig.draw(&colour, &depth);
    d.pixelShader = &rig.cut_shader;
    d.state.blendEnable = 1;
    d.state.blendOp = gpu::OP_ADD;
    d.state.srcColour = d.state.srcAlpha = gpu::BLEND_ZERO;
    d.state.dstColour = d.state.dstAlpha = gpu::BLEND_ONE;
    d.state.depthWrite = 0;
    d.state.stencilEnable = 1;
    d.state.stencilWrite = 0xFF;
    d.state.cull = gpu::CULL_FRONT;
    d.scissor = RECT{0, 0, 100, 100};
    d.geometry = geometry;
    d.vertices = nullptr;
    d.indices = nullptr;
    return d;
}

// Kept geometry of one triangle.
struct Triangle {
    gpu::Geometry geometry;
    explicit Triangle(Rig& rig) {
        const float values[24] = {};
        const uint32_t list[3] = {0, 1, 2};
        rig.create_geometry(geometry, values, 3, list, 3);
        fake_gxm::clear_log();
    }
};

std::string last_line(const Rig& rig, const std::string& start) {
    std::string found;
    for (const std::string& line : rig.sink_lines)
        if (line.rfind(start, 0) == 0) found = line;
    return found;
}

}  // namespace

TEST_CASE("a draw that draws nothing makes no GXM call, and the draws around it make the calls they make without it") {
    const auto frame = [](bool with_volume) {
        Rig rig;
        rig.generation = 1;   // the constants are copied once: the slot holds the same with and without the volume
        MainTargets main(rig);
        gpu::Texture colour, depth;   // the volume's own targets: drawn, it would end the scene and begin another
        rig.create_target(colour, 640, 480);
        rig.create_target(depth, 640, 480, gpu::FORMAT_DEPTH);
        Triangle triangle(rig);
        rig.submit(rig.draw(&main.colour, &main.depth));
        if (with_volume) {
            rig.alpha = kNothing;
            rig.submit(shadow_volume(rig, colour, depth, &triangle.geometry));
            rig.alpha = 0;
        }
        rig.submit(rig.draw(&main.colour, &main.depth));
        rig.end_frame(main.colour, 640, 480);
        return Rig::normalized();
    };
    const Lines without = frame(false);
    CHECK_FALSE(without.empty());
    CHECK(frame(true) == without);
}

TEST_CASE("the frame check's second drawing draws what the first left out, with the game's test") {
    Rig rig;
    MainTargets main(rig);
    Triangle triangle(rig);
    const gpu::Draw volume = shadow_volume(rig, main.colour, main.depth, &triangle.geometry);
    rig.alpha = kNothing;
    rig.submit(volume);
    CHECK(fake_gxm::log().empty());
    rig.sink->keep_alpha_test(true);
    rig.submit(volume);
    CHECK(fake_gxm::lines("draw ").size() == 1);
    const Lines programs = fake_gxm::lines("fprog");
    REQUIRE(programs.size() == 1);
    CHECK(programs[0].rfind("fprog f105", 0) == 0);   // with the test; f106 is without
    rig.sink->keep_alpha_test(false);
    fake_gxm::clear_log();
    rig.submit(volume);
    CHECK(fake_gxm::log().empty());
}

TEST_CASE("a shadow volume that may draw something is drawn without test or fragment program") {
    Rig rig;
    MainTargets main(rig);
    Triangle triangle(rig);
    rig.alpha = static_cast<uint8_t>(AlphaDecision::kRemovedOpaque);
    rig.submit(shadow_volume(rig, main.colour, main.depth, &triangle.geometry));
    CHECK(fake_gxm::lines("fragment_enable") == Lines{"fragment_enable 0"});
    CHECK(fake_gxm::lines("draw ").size() == 1);
}

TEST_CASE("the census counts what was left out in the alpha test line and in no other total") {
    Rig rig;
    MainTargets main(rig);
    fake_gxm::advance_time(6000000);   // a frame is counted every five seconds: the next one is
    rig.end_frame(main.colour, 640, 480);
    rig.submit(rig.draw(&main.colour, &main.depth));
    rig.recorder.leave_out(600);       // a volume the device left out of the ring
    rig.alpha = kNothing;
    rig.submit(rig.draw(&main.colour, &main.depth));   // one the frame check records
    rig.end_frame(main.colour, 640, 480);
    CHECK(last_line(rig, "gxm census of frame").find(": 1 draws:") != std::string::npos);
    CHECK(last_line(rig, "gxm census alpha test").find(" draws nothing 2/603,") != std::string::npos);
    // the next counted frame starts from 0
    rig.alpha = 0;
    fake_gxm::advance_time(6000000);
    rig.end_frame(main.colour, 640, 480);
    rig.sink_lines.clear();
    rig.submit(rig.draw(&main.colour, &main.depth));
    rig.end_frame(main.colour, 640, 480);
    const std::string next = last_line(rig, "gxm census alpha test");
    CHECK_FALSE(next.empty());
    CHECK(next.find("draws nothing") == std::string::npos);
}

namespace {

// What RunPass gives a draw whose mesh is not drawn whole (run_pass.h), by hand.
struct Ranges {
    jet2::gxm::RunList head;
    jet2::gxm::DrawRange ranges[2];
};

}  // namespace

TEST_CASE("kept geometry whose runs were tested is drawn a range at a time, and not at all with none") {
    Rig rig;
    MainTargets main(rig);
    gpu::Geometry quad;
    float vertices[32] = {};
    const uint32_t indices[6] = {0, 1, 2, 2, 1, 3};
    rig.create_geometry(quad, vertices, 4, indices, 6);
    Ranges list{{2}, {{0, 3}, {3, 3}}};
    rig.runs = &list.head;
    gpu::Draw d = rig.draw(&main.colour, &main.depth);
    d.geometry = &quad;
    d.vertices = nullptr;
    d.indices = nullptr;
    d.indexCount = 0;
    d.stride = 0;

    fake_gxm::clear_log();
    rig.submit(d);
    Lines draws = fake_gxm::lines("draw");
    REQUIRE(draws.size() == 2);
    CHECK(draws[0].rfind("draw prim=00000000 u16 gxm-geometry+128 n=3", 0) == 0);
    CHECK(draws[1].rfind("draw prim=00000000 u16 gxm-geometry+134 n=3", 0) == 0);

    list.head.count = 0;   // nothing of it may show: no call for it at all
    fake_gxm::clear_log();
    rig.submit(d);
    CHECK(fake_gxm::lines("draw").empty());
    CHECK(fake_gxm::lines("vprog").empty());

    rig.runs = nullptr;   // not tested, or nothing to leave out: the whole mesh
    fake_gxm::clear_log();
    rig.submit(d);
    draws = fake_gxm::lines("draw");
    REQUIRE(draws.size() == 1);
    CHECK(draws[0].rfind("draw prim=00000000 u16 gxm-geometry+128 n=6", 0) == 0);

    // the check's second drawing takes whole meshes, those with nothing to show too
    rig.runs = &list.head;
    rig.sink->use_whole_meshes(true);
    fake_gxm::clear_log();
    rig.submit(d);
    draws = fake_gxm::lines("draw");
    REQUIRE(draws.size() == 1);
    CHECK(draws[0].rfind("draw prim=00000000 u16 gxm-geometry+128 n=6", 0) == 0);
}

// ---- M41: what a draw takes over from the one before ------------------------------------------------------------------

namespace {

// Draws in which one thing the programs are made of changes at a time, and some that change nothing of them; the log of
// the calls, and in `kept` the draws that took the programs of the one before. With `ask_always` the sink forgets the
// last draw's programs before each draw (release_shader), so every draw asks the cache.
Lines varied_draws(bool ask_always, uint32_t& kept) {
    Rig rig;
    MainTargets main(rig);
    gpu::Texture half, half_depth;
    rig.create_target(half, 320, 240);
    rig.create_target(half_depth, 320, 240, gpu::FORMAT_DEPTH);

    // two packed layouts of one stride, and a mesh of 32-bit indices
    jet2gxm::VertexLayouts layouts;
    uint8_t types[16] = {};
    types[0] = 0x42, types[3] = 0x40;
    const jet2gxm::VertexLayout* colour_last = layouts.intern(1 | 1u << 3, types);
    types[0] = 0x40, types[3] = 0x42;
    const jet2gxm::VertexLayout* colour_first = layouts.intern(1 | 1u << 3, types);
    REQUIRE(colour_last != nullptr);
    REQUIRE(colour_first != nullptr);
    REQUIRE(colour_last->stride == colour_first->stride);
    float quad_vertices[32] = {};
    const uint32_t quad_indices[3] = {0, 1, 2};
    gpu::Geometry packed, repacked, large;
    gpu::Shader missing;   // not in the bank: the fallback program
    rig.create_shader(missing, gpu::STAGE_VERTEX, "vs_missing", 1 | 1u << 3);
    for (auto [geometry, layout] : {std::pair{&packed, colour_last}, std::pair{&repacked, colour_first}}) {
        std::string err;
        geometry->keep(rig.storage.geometry.reserve(32, 4, 3, err, layout));
        REQUIRE_MESSAGE(geometry->kept != nullptr, err);
        CHECK(rig.recorder.create_geometry(geometry, quad_vertices, 32, 4, quad_indices, 3));
        rig.play();
    }
    std::vector<float> many(70000 * 8);
    const uint32_t far_indices[3] = {0, 1, 69999};
    rig.create_geometry(large, many.data(), 70000, far_indices, 3);

    fake_gxm::clear_log();
    const uint32_t before = rig.sink->programs_kept();
    const auto submit = [&](const gpu::Draw& draw, bool without_blur = false, bool blend_off = false,
                            bool without_scale = false) {
        if (ask_always) rig.sink->release_shader(nullptr);
        rig.submit(draw, without_blur, blend_off, without_scale);
    };
    gpu::Draw d = rig.draw(&main.colour, &main.depth);
    submit(d);
    submit(d);                                       // kept
    d.state.cull = gpu::CULL_NONE;
    submit(d);
    submit(d);                                       // kept
    d.state.blendEnable = 1;
    d.state.srcColour = gpu::BLEND_SRC_ALPHA;
    d.state.dstColour = gpu::BLEND_INV_SRC_ALPHA;
    submit(d);
    submit(d, false, true);                          // drawn opaque
    d.pixelShader = &rig.cut_shader;
    submit(d);
    rig.alpha = static_cast<uint8_t>(AlphaDecision::kRemovedOpaque);
    submit(d);                                       // without the alpha test
    rig.alpha = 0;
    d.pixelShader = &rig.pixel_shader;
    submit(d, true);                                 // without the blur taps
    submit(d, true, false, true);                    // and without the texture scale
    submit(d, true, false, true);                    // kept
    std::vector<float> wider(3 * 10);
    d.vertices = wider.data();
    d.stride = 40;
    submit(d);
    d.viewport[2] = 320;
    submit(d);                                       // kept: a viewport is no part of the programs
    d.pixelShader = &rig.cut_shader;                 // only the pixel shader, and back
    submit(d);
    d.pixelShader = &rig.pixel_shader;
    submit(d);
    d.vertexShader = &missing;                       // only the vertex shader (the fallback's), and back
    submit(d);
    d.vertexShader = &rig.vertex_shader;
    submit(d);
    d.colour = &half;                                // kept: another target, the same format
    d.depth = &half_depth;
    submit(d);
    d.colour = &main.colour;
    d.depth = &main.depth;
    submit(d);                                       // kept
    d.vertices = nullptr;
    d.indices = nullptr;
    d.indexCount = 0;
    d.stride = 0;
    d.geometry = &packed;
    submit(d);
    d.geometry = &repacked;                          // the same stride, other attribute formats
    submit(d);
    submit(d);                                       // kept
    d.geometry = &large;                             // 32-bit indices
    submit(d);
    kept = rig.sink->programs_kept() - before;
    return Rig::normalized();
}

}  // namespace

TEST_CASE("a draw takes the programs of the one before when all they are made of is the same, with the same calls") {
    uint32_t kept = 0, asked = 0;
    const Lines with = varied_draws(false, kept);
    const Lines without = varied_draws(true, asked);
    CHECK(kept == 7);
    CHECK(asked == 0);
    CHECK(with == without);
}

TEST_CASE("the changes counted are those of each draw against the one before, as means a frame") {
    gpu::Texture colour, other;
    gpu::State state{};
    state.writeMask = 15;
    gpu::Sampler sampler{};
    const float viewport[4] = {0, 0, 640, 480};
    const RECT scissor{0, 0, 640, 480};
    SinkDraw draw{};
    draw.colour = &colour;
    draw.state = &state;
    draw.viewport = viewport;
    draw.scissor = &scissor;
    draw.textures[0] = &other;
    draw.samplers[0] = &sampler;

    DrawChanges changes;
    std::string line;
    CHECK_FALSE(changes.line(line));   // no frame yet
    changes.count(draw, false);        // the first: against nothing
    changes.count(draw, true);         // all the same
    changes.count(draw, true);
    gpu::State culled = state;
    culled.cull = gpu::CULL_BACK;
    draw.state = &culled;
    changes.count(draw, false);        // another state
    gpu::Sampler linear = sampler;
    linear.minLinear = 1;
    draw.samplers[0] = &linear;
    changes.count(draw, true);         // another sampler
    changes.frame();
    REQUIRE(changes.line(line));
    CHECK(line ==
          "gxm: changes: a frame 5 draws, as the draw before: programs 3, state 3, viewport 4, scissor 4, targets 4, "
          "textures 4, samplers 4, constants 5, mesh 0; all but constants and mesh 2");
    CHECK_FALSE(changes.line(line));   // counted once
}

TEST_CASE("JET2_GXM_CHANGES logs the counts once a second, and nothing without it") {
    for (const bool wanted : {true, false}) {
        CAPTURE(wanted);
        Rig rig({}, false, true, wanted);
        MainTargets main(rig);
        gpu::Texture back;
        rig.create_target(back, 640, 480);
        rig.end_frame(back, 640, 480);
        rig.submit(rig.draw(&main.colour, &main.depth));
        fake_gxm::advance_time(1000000);
        rig.end_frame(back, 640, 480);
        uint32_t lines = 0;
        for (const std::string& logged : rig.sink_lines) lines += logged.rfind("gxm: changes:", 0) == 0;
        CHECK(lines == (wanted ? 1u : 0u));
    }
}

TEST_CASE("a draw of a kept mesh reads it from the mesh's own line") {
    static_assert(alignof(gpu::Geometry) == 32, "");
    Rig rig;
    MainTargets main(rig);
    gpu::Geometry quad, other;
    float vertices[32] = {};
    const uint32_t indices[6] = {0, 1, 2, 2, 1, 3};
    rig.create_geometry(quad, vertices, 4, indices, 6);
    rig.create_geometry(other, vertices, 3, indices, 3);
    rig.generation = 1;   // the constants' blocks are reused, so a repeated draw makes the same calls
    gpu::Draw d = rig.draw(&main.colour, &main.depth);
    d.geometry = &quad;
    d.vertices = nullptr;
    d.indices = nullptr;
    d.indexCount = 0;
    d.stride = 0;
    jet2gxm::KeptGeometry* const kept = quad.kept;
    rig.submit(d);   // whatever is set once is set
    fake_gxm::clear_log();
    rig.submit(d);
    const Lines own = Rig::normalized();
    CHECK(fake_gxm::lines("draw")[0].find(" n=6") != std::string::npos);
    // the KeptGeometry behind the handle changed for another mesh's: the line does not notice
    quad.kept = other.kept;
    fake_gxm::clear_log();
    rig.submit(d);
    CHECK(Rig::normalized() == own);
    CHECK(fake_gxm::lines("draw")[0].find(" n=6") != std::string::npos);
    quad.kept = kept;
}
