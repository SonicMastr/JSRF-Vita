// gxm_sink.h: record streams played through the real Player into the sink, with the exact libgxm calls expected.
//
// Numbering in the logs: the sink's white textures are t1 (2D) and t2 (cube), its scratch depth buffer is d1; display
// buffers are c100 to c102 with sync0 to sync2. Targets and textures are numbered in the order they are made.
#include <doctest.h>

#include "sink_rig.h"

using namespace jet2::gxm;
using sink_test::Rig;

namespace {

using Lines = std::vector<std::string>;

struct MainTargets {
    gpu::Texture colour{1}, depth{2};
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

TEST_CASE("targets are made from their records") {
    Rig rig;
    fake_gxm::clear_log();
    gpu::Texture colour{1}, depth{2};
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
                "fprog f8", "stream 0 sink", "vubo 0 sink", "fubo 0 sink",
                "tex 0 t1 filter=0/0/0 addr=2,2 bias=31 mips=1", "draw prim=0c000000 u16 sink n=4",
                // the draw: only what differs from the clear
                "depth_func 6", "depth_write 1", "cull 2", "vprog v100/32/u16", "fprog f101",
                "stream 0 slot0+112", "vubo 0 slot0+0", "fubo 0 slot0+64", "draw prim=00000000 u16 slot0+208 n=3"});
}

TEST_CASE("a repeated draw sets only the new vertex address; a state change sets its own calls") {
    Rig rig;
    MainTargets main(rig);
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
    gpu::Texture small{3};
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
    gpu::Texture small{3};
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
    gpu::Texture other{3};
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
    CHECK(fake_gxm::lines("fprog") == Lines{"fprog f8:m15"});   // colour is kept: blend ZERO/ONE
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
    gpu::Texture shadow{3};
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
    gpu::Texture front{3};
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

TEST_CASE("EndFrame draws the picture centred into the display buffer and Present queues it") {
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

TEST_CASE("the display buffers take turns, vsync follows SetVSync, and a full screen picture needs no border") {
    Rig rig;
    gpu::Texture back{1};
    rig.create_target(back, 960, 544);
    rig.end_frame(back, 960, 544);
    CHECK(fake_gxm::lines("draw").size() == 1);
    rig.recorder.set_vsync(false);
    fake_gxm::clear_log();
    rig.end_frame(back, 960, 544);
    CHECK(fake_gxm::lines("queue") == Lines{"queue sync0 sync1 display1+0 vsync=0"});
    CHECK(fake_gxm::lines("begin_scene") == Lines{"begin_scene 960x544 colour=c101 depth=d1 sync=sync1"});
}

TEST_CASE("Present waits for frame N-2 and publishes finished frames") {
    Rig rig;
    gpu::Texture back{1};
    rig.create_target(back, 640, 480);
    rig.end_frame(back, 640, 480);
    rig.end_frame(back, 640, 480);
    CHECK(rig.completed_serial.load() == 0xFFFFFFFF);
    fake_gxm::clear_log();
    rig.end_frame(back, 640, 480);   // frame 2: waits for frame 0
    CHECK(fake_gxm::lines("wait") == Lines{"wait 1"});
    CHECK(rig.completed_serial.load() == 0);

    fake_gxm::set_gpu_done(&rig.words[1], 2);   // frame 1 done early
    fake_gxm::clear_log();
    rig.end_frame(back, 640, 480);   // frame 3: waits for frame 1, which is already done
    CHECK(fake_gxm::lines("wait").empty());
    CHECK(rig.completed_serial.load() == 1);
}

TEST_CASE("a released texture is freed only when the last frame that sampled it is complete") {
    Rig rig;
    MainTargets main(rig);
    gpu::Texture picture{3};
    rig.create_texture(picture, 16, 16);
    CHECK(rig.staging.live() == 0);
    const size_t live = rig.sink->resources().live_textures();

    gpu::Draw d = rig.draw(&main.colour, &main.depth);
    d.textures[0] = &picture;
    rig.submit(d);
    CHECK(fake_gxm::lines("tex 0 t4").size() == 1);
    rig.recorder.release_texture(&picture);
    rig.end_frame(main.colour, 640, 480);
    CHECK(rig.sink->resources().live_textures() == live);

    rig.end_frame(main.colour, 640, 480);
    CHECK(rig.sink->resources().live_textures() == live);
    rig.end_frame(main.colour, 640, 480);   // waits for frame 0, which sampled it
    CHECK(rig.sink->resources().live_textures() == live - 1);
}

TEST_CASE("uniform blocks shorter than the program's are copied into scratch with zeros") {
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
    CHECK(rig.sink->stats().padded_uniforms == 2);
}

TEST_CASE("a kept line strip is drawn as the lines of its indices") {
    Rig rig;
    MainTargets main(rig);
    gpu::Geometry strip{1};
    float vertices[32] = {};
    const uint32_t indices[4] = {0, 1, 2, 3};
    CHECK(rig.recorder.create_geometry(&strip, vertices, 32, 4, indices, 4));
    rig.play();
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
    gpu::Geometry quad{1};
    float vertices[32] = {};
    const uint32_t indices[6] = {0, 1, 2, 2, 1, 3};
    CHECK(rig.recorder.create_geometry(&quad, vertices, 32, 4, indices, 6));
    rig.play();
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
    gpu::Shader unknown{9};
    d = rig.draw(&main.colour, &main.depth);
    d.vertexShader = &unknown;
    rig.submit(d);
    gpu::Texture floats{4};
    rig.create_target(floats, 64, 64, gpu::FORMAT_FLOAT16);
    rig.submit(rig.draw(&floats, nullptr));
    CHECK(fake_gxm::lines("draw").empty());
    const SinkStats& stats = rig.sink->stats();
    CHECK(stats.skipped[static_cast<int>(Skip::kPoints)] == 1);
    CHECK(stats.skipped[static_cast<int>(Skip::kScissor)] == 1);
    CHECK(stats.skipped[static_cast<int>(Skip::kNoShader)] == 1);
    CHECK(stats.skipped[static_cast<int>(Skip::kNoTarget)] == 1);
    CHECK(stats.gaps.of(Gap::kTargetFormat) == 1);
    CHECK(std::string(skip_name(Skip::kPoints)) == "points");
}

TEST_CASE("Read draws a pending clear, waits for the GPU and returns the pixels") {
    Rig rig;
    gpu::Texture target{1};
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
    gpu::Texture back{1};
    rig.create_target(back, 640, 480);
    rig.end_frame(back, 640, 480);
    rig.idle_us = 3;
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
