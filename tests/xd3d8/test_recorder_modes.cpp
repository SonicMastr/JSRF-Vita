// The recorder's modes (spec M18-D4.3, D4.5; plan Task T2.7): `deferred` runs every packet a frame late on the front's
// thread, so a packet that is not self-contained changes the frame lists, and identical frame lists in `inline` and
// `deferred` show that every packet carries what its production reads. Also the waits, the entry check and the rows'
// classes.
#include <doctest/doctest.h>

#include <xplat/xplat.h>

#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "../xshader/microcode_builder.h"
#include "d3d_fixture.h"
#include "frame_record.h"
#include "guest_ptr.h"
#include "recorder.h"
#include "shaders.h"

using namespace xd3d8;

namespace {

// Each finished frame, serialized as --record-frames writes it (host_common/frame_record.h): equal bytes are equal
// frame lists, the textures and vertices included.
// In `thread` mode the recorder thread finishes the frames, so this runs there: a CHECK (doctest's assertions may be
// used from other threads; a REQUIRE's throw may not), and the test reads g_frames only after a wait or a join orders
// it after the thread's writes.
std::vector<std::vector<uint8_t>> g_frames;
void capture_frame(const rhi::FrameList& frame) {
    std::string err;
    g_frames.push_back(host::serialize_frame_alone(frame, err));
    CHECK_MESSAGE(err.empty(), err);
}

// The mode for the next CreateDevice, and frame capture, for one test; inline again afterwards.
struct ModeScope {
    ModeScope(RecorderMode mode, size_t ring_bytes) {
        g_frames.clear();
        set_recorder_mode(mode, ring_bytes);
        set_frame_finished(&capture_frame);
    }
    ~ModeScope() {
        set_frame_finished(nullptr);
        set_recorder_mode(RecorderMode::Inline, 0);
        set_gpu_vertex_recording(false);
    }
};

struct ColorVertex {
    float x, y, z;
    uint32_t diffuse;
};
struct LitVertex {   // FVF 0x012: XYZ | NORMAL
    float position[3];
    float normal[3];
};
struct ScreenVertex {   // FVF 0x104: XYZRHW | TEX1
    float x, y, z, rhw;
    float u, v;
};
struct ShaderVertex {   // vs144's declaration: v0 FLOAT3, v1 FLOAT3, v2 FLOAT2
    float position[3];
    float normal[3];
    float uv[2];
};
const DWORD kVs144Declaration[] = {0x20000000, 0x40320000, 0x40320001, 0x40220002, 0xFFFFFFFF};

DWORD create_vs144_like_shader() {
    const std::vector<uint32_t> program = xshader_test::vs144_like_program();
    DWORD handle = 0;
    REQUIRE(D3DDevice_CreateVertexShader(g(kVs144Declaration, 5), g(program.data(), program.size()), g(&handle), 0) ==
            kS_OK);
    for (const xshader_test::ConstantValue& k : xshader_test::vs144_like_constants()) {
        const float value[4] = {k.x, k.y, k.z, k.w};
        D3DDevice_SetVertexShaderConstant(k.reg, g_as<float>(value), 1);
    }
    return handle;
}

D3DTexture* filled_texture(UINT size, uint8_t seed) {
    D3DTexture* texture = nullptr;
    REQUIRE(D3DDevice_CreateTexture(size, size, 1, 0, 0x06, 0, out(texture)) == kS_OK);   // A8R8G8B8, swizzled
    D3DLOCKED_RECT locked{};
    REQUIRE(D3DTexture_LockRect(gp(texture), 0, g(&locked), nullptr, 0) == kS_OK);
    uint8_t* p = detail::guest_ptr<uint8_t>(locked.pBits);
    for (UINT i = 0; i < size * size * 4; ++i) p[i] = uint8_t(i * 13 + seed);
    return texture;
}

void select_texture_stage(D3dFixture& f) {
    f.set_stage_state(0, 12, 2);   // COLOROP SELECTARG1
    f.set_stage_state(0, 14, 2);   // COLORARG1 TEXTURE
    f.set_stage_state(0, 16, 2);   // ALPHAOP SELECTARG1
    f.set_stage_state(0, 18, 2);   // ALPHAARG1 TEXTURE
}

void untextured_stage(D3dFixture& f) {
    f.set_stage_state(0, 12, 1);   // COLOROP DISABLE
    f.set_stage_state(0, 16, 1);
}

void draw_colored(DWORD prim, uint32_t color, float x0) {
    D3DDevice_SetVertexShader(0x042);   // XYZ | DIFFUSE
    const ColorVertex v[4] = {{x0, 0, 0.5f, color}, {x0 + 1, 0, 0.5f, color}, {x0, 1, 0.5f, color},
                              {x0 + 1, 1, 0.5f, color}};
    D3DDevice_DrawVerticesUP(prim, 4, g_as<BYTE>(v), sizeof(ColorVertex));
}

// A sequence of calls that sends every packet type: DeviceParams (CreateDevice), Transform, Material, Light,
// LightEnable, Viewport, Clear, OpenFrame and BeginPass (the frame's first pass), Snapshot and Draw (every draw entry),
// Immediate (Begin/End), TextureCreate and TextureUpload (a bind), EndPass (a target change), VertexConstants and
// ViewportConstants (program draws, one refused after its viewport registers), Retire (DeleteVertexShader),
// TextureDestroy (a Release) and Present (Swap). The front changes the state it already sent between the packets, so
// a packet that kept a pointer instead of a copy would read the wrong bytes a frame later.
void run_every_packet_type(D3dFixture& f) {
    create_jsrf_device();
    // Frame 1: fixed function, lit and unlit, the immediate path and a texture.
    D3DMATRIX world{};
    for (int i = 0; i < 4; ++i) world.m[i][i] = 0.5f;
    world.m[3][0] = 0.25f;
    D3DDevice_SetTransform(6, g(&world));
    D3DMATERIAL8 material{};
    material.Diffuse = {0.25f, 0.5f, 0.75f, 1.0f};
    D3DDevice_SetMaterial(g(&material));
    D3DLIGHT8 light{};
    light.Type = 3;   // DIRECTIONAL
    light.Diffuse = {1, 0.5f, 0.25f, 1};
    light.Direction = {0, 0, 1};
    D3DDevice_SetLight(0, g(&light));
    D3DDevice_LightEnable(0, 1);
    const D3DVIEWPORT8 vp{0, 0, 640, 480, 0.0f, 1.0f};
    D3DDevice_SetViewport(g(&vp));
    D3DDevice_Clear(0, nullptr, 0x3, 0xFF102030, 1.0f, 0);
    untextured_stage(f);
    D3DDevice_SetVertexShader(0x012);   // XYZ | NORMAL: lit
    const LitVertex lit[3] = {{{0, 0, 0}, {0, 0, -1}}, {{1, 0, 0}, {0, 0, -1}}, {{0, 1, 0}, {0, 0, -1}}};
    D3DDevice_DrawVerticesUP(4, 3, g_as<BYTE>(lit), sizeof(LitVertex));
    light.Diffuse = {0, 1, 0, 1};       // the light changes after its packet was sent
    D3DDevice_SetLight(0, g(&light));
    D3DDevice_DrawVerticesUP(4, 3, g_as<BYTE>(lit), sizeof(LitVertex));
    f.set_render_state(92, 0);          // LIGHTING off
    draw_colored(5, 0xFF00FF00, 0);
    f.set_render_state(61, 0x40);       // ALPHAREF: a new snapshot
    draw_colored(6, 0x80FF0000, 2);
    const uint16_t indices[6] = {0, 1, 2, 2, 1, 3};
    const ColorVertex quad[4] = {{0, 0, 0, 0xFFFFFFFF}, {1, 0, 0, 0xFF0000FF}, {0, 1, 0, 0xFF00FF00},
                                 {1, 1, 0, 0xFFFF0000}};
    D3DDevice_DrawIndexedVerticesUP(4, 6, g_as<uint16_t>(indices), g_as<BYTE>(quad), sizeof(ColorVertex));
    D3DDevice_SetVertexShader(0x1C4);   // the immediate path's FVF
    D3DDevice_Begin(6);
    D3DDevice_SetVertexData4f(3, 0.5f, 0.25f, 0.0f, 0.75f);
    for (int corner = 0; corner < 4; ++corner) {
        D3DDevice_SetVertexData2f(9, float(corner & 1), float(corner >> 1));
        D3DDevice_SetVertexData4f(-1, float(corner & 1) * 64, float(corner >> 1) * 64, 0.5f, 0.5f);
    }
    D3DDevice_End();
    D3DTexture* texture = filled_texture(8, 3);
    select_texture_stage(f);
    D3DDevice_SetTexture(0, gp(texture));
    D3DDevice_SetVertexShader(0x104);
    const ScreenVertex screen[3] = {{0, 0, 0.5f, 1, 0, 0}, {32, 0, 0.5f, 1, 1, 0}, {0, 32, 0.5f, 1, 0, 1}};
    D3DDevice_DrawVerticesUP(4, 3, g_as<BYTE>(screen), sizeof(ScreenVertex));
    D3DDevice_Swap(0);

    // Frame 2: a render target, vertex programs (one refused after its viewport registers), a retired shader and a
    // destroyed texture.
    D3DTexture* target = nullptr;
    REQUIRE(D3DDevice_CreateTexture(64, 64, 1, 0, 0x12, 0, out(target)) == kS_OK);   // LIN_A8R8G8B8
    D3DSurface* level = nullptr;
    REQUIRE(D3DTexture_GetSurfaceLevel(gp(target), 0, out(level)) == kS_OK);
    D3DSurface* back = nullptr;
    D3DSurface* back_depth = nullptr;
    D3DDevice_GetBackBuffer(0, 0, out(back));
    D3DDevice_GetDepthStencilSurface(out(back_depth));
    REQUIRE(D3DDevice_SetRenderTarget(gp(level), nullptr) == kS_OK);
    D3DDevice_Clear(0, nullptr, 0x1, 0xFF0000FF, 1.0f, 0);
    untextured_stage(f);
    draw_colored(5, 0xFFFFFF00, 0);
    REQUIRE(D3DDevice_SetRenderTarget(gp(back), gp(back_depth)) == kS_OK);
    const DWORD cpu_shader = create_vs144_like_shader();   // made with GPU recording off: no GPU program
    set_gpu_vertex_recording(true);
    const DWORD gpu_shader = create_vs144_like_shader();
    const ShaderVertex sv[3] = {{{0, 0, 0}, {0, 0, 1}, {0, 0}}, {{1, 0, 0}, {0, 0, 1}, {1, 0}},
                                {{0, 1, 0}, {0, 0, 1}, {0, 1}}};
    D3DDevice_SetVertexShader(gpu_shader);
    D3DDevice_DrawVerticesUP(4, 3, g_as<BYTE>(sv), sizeof(ShaderVertex));
    const float changed[4] = {0.5f, 0.25f, 2.0f, 1.0f};
    D3DDevice_SetVertexShaderConstant(4, g_as<float>(changed), 1);   // after the first program draw's packets
    D3DDevice_DrawVerticesUP(4, 3, g_as<BYTE>(sv), sizeof(ShaderVertex));
    D3DDevice_SetVertexShader(cpu_shader);   // refused: no GPU program, after the viewport registers
    D3DDevice_DrawVerticesUP(4, 3, g_as<BYTE>(sv), sizeof(ShaderVertex));
    set_gpu_vertex_recording(false);
    D3DDevice_SetVertexShader(cpu_shader);   // the CPU interpreter's path
    D3DDevice_DrawVerticesUP(4, 3, g_as<BYTE>(sv), sizeof(ShaderVertex));
    D3DDevice_SetVertexShader(0x042);
    D3DDevice_DeleteVertexShader(gpu_shader);
    D3DDevice_DeleteVertexShader(cpu_shader);
    select_texture_stage(f);
    D3DDevice_SetTexture(0, gp(target));     // the target's texture, drawn on screen
    D3DDevice_SetVertexShader(0x104);
    D3DDevice_DrawVerticesUP(4, 3, g_as<BYTE>(screen), sizeof(ScreenVertex));
    D3DDevice_SetTexture(0, nullptr);
    D3DResource_Release(resource(texture));
    D3DDevice_Swap(0);

    // Frame 3: the target's memory freed (its textures destroyed), and a draw.
    D3DResource_Release(resource(level));
    D3DResource_Release(resource(target));
    D3DResource_Release(resource(back));
    D3DResource_Release(resource(back_depth));
    untextured_stage(f);
    draw_colored(5, 0xFF808080, 1);
    D3DDevice_Swap(0);
    D3DDevice_Swap(0);   // a Swap with nothing recorded
}

// The frames a sequence finishes in `mode`, the device destroyed (which runs whatever is pending).
template <typename Fn>
std::vector<std::vector<uint8_t>> frames_of(RecorderMode mode, size_t ring_bytes, Fn&& sequence) {
    ModeScope scope(mode, ring_bytes);
    {
        D3dFixture f;
        sequence(f);
    }
    return g_frames;
}

}  // namespace

TEST_CASE("M18-D4.3: a sequence of every packet type gives the same frame lists in inline and deferred mode") {
    const auto inline_frames = frames_of(RecorderMode::Inline, 0, run_every_packet_type);
    REQUIRE(inline_frames.size() == 4);
    CHECK(frames_of(RecorderMode::Inline, 0, run_every_packet_type) == inline_frames);   // the comparison's premise
    CHECK(frames_of(RecorderMode::Deferred, 1u << 20, run_every_packet_type) == inline_frames);
    // A 64 KiB ring: the back runs at room waits as well.
    CHECK(frames_of(RecorderMode::Deferred, 64u << 10, run_every_packet_type) == inline_frames);
}

TEST_CASE("M18-D4.5: thread mode gives the same frame lists as inline mode, the 64 KiB ring's room waits included") {
    const auto inline_frames = frames_of(RecorderMode::Inline, 0, run_every_packet_type);
    REQUIRE(inline_frames.size() == 4);
    for (int round = 0; round < 3; ++round) {   // the thread's timing differs every run; the frames must not
        CHECK(frames_of(RecorderMode::Thread, 1u << 20, run_every_packet_type) == inline_frames);
        CHECK(frames_of(RecorderMode::Thread, 64u << 10, run_every_packet_type) == inline_frames);
    }
}

TEST_CASE("M18-D4.2: both capture copies (--d3d-copy prefetch and plain) give inline mode's frame lists") {
    const auto inline_frames = frames_of(RecorderMode::Inline, 0, run_every_packet_type);
    REQUIRE(inline_frames.size() == 4);
    for (const CaptureCopy copy : {CaptureCopy::Plain, CaptureCopy::Prefetch}) {
        INFO(int(copy));
        set_capture_copy(copy);
        CHECK(frames_of(RecorderMode::Deferred, 64u << 10, run_every_packet_type) == inline_frames);
        CHECK(frames_of(RecorderMode::Thread, 64u << 10, run_every_packet_type) == inline_frames);
    }
    set_capture_copy(CaptureCopy::Prefetch);   // the default, for the tests after this one
}

namespace {

// Spec M24-D3: runs of SetTransform and SetVertexShaderConstant between draws, each run ending at a draw, a Swap or
// another packet, with the same matrices and constants changed again after they were sent: the batch must keep each
// call's bytes, in order. Returns the packets the front sent.
uint64_t run_setter_runs(D3dFixture&) {
    create_jsrf_device();
    for (int frame = 0; frame < 2; ++frame) {
        for (int object = 0; object < 6; ++object) {
            D3DMATRIX world{};
            for (int i = 0; i < 4; ++i) world.m[i][i] = 0.5f + 0.125f * float(object);
            world.m[3][0] = 0.25f * float(object);
            D3DDevice_SetTransform(6, g(&world));
            world.m[3][1] = 1.0f;   // rewritten after the call: the batch holds the call's copy
            D3DDevice_SetTransform(0, g(&world));
            float constants[8] = {float(object), 1, 2, 3, 0.5f, 0.25f, float(frame), 1};
            D3DDevice_SetVertexShaderConstant(4, g_as<float>(constants), 2);
            constants[0] = -1;      // rewritten after the call
            D3DDevice_SetVertexShaderConstant(-96, g_as<float>(constants), 1);
            draw_colored(5, 0xFF000000u | uint32_t(object * 40), float(object));
        }
        const D3DMATRIX projection{};
        D3DDevice_SetTransform(1, g(&projection));   // a run that ends at the Swap
        D3DDevice_Swap(0);
    }
    return detail::device().recorder.counts().packets;
}

}  // namespace

TEST_CASE("M24-D3: deferred and thread mode batch the setter runs, with inline mode's frames and fewer packets") {
    uint64_t inline_packets = 0, deferred_packets = 0, thread_packets = 0;
    const auto inline_frames =
        frames_of(RecorderMode::Inline, 0, [&](D3dFixture& f) { inline_packets = run_setter_runs(f); });
    REQUIRE(inline_frames.size() == 2);
    CHECK(frames_of(RecorderMode::Deferred, 64u << 10, [&](D3dFixture& f) { deferred_packets = run_setter_runs(f); }) ==
          inline_frames);
    CHECK(frames_of(RecorderMode::Thread, 64u << 10, [&](D3dFixture& f) { thread_packets = run_setter_runs(f); }) ==
          inline_frames);
    // Inline sends each call: 4 setter packets an object. The batched modes send one StateBatch per run instead.
    CHECK(deferred_packets + 2 * 3 * 6 <= inline_packets);
    CHECK(thread_packets == deferred_packets);
}

TEST_CASE("M18-D4.3: in deferred mode frame N's packets run during Swap N+1, and stop_recorder runs the rest") {
    ModeScope scope(RecorderMode::Deferred, 1u << 20);
    D3dFixture f;
    create_jsrf_device();
    draw_colored(5, 0xFFFFFFFF, 0);
    D3DDevice_Swap(0);
    CHECK(g_frames.empty());   // frame 1's packets wait in the ring
    draw_colored(5, 0xFF000000, 0);
    D3DDevice_Swap(0);
    CHECK(g_frames.size() == 1);
    const detail::Recorder::Counts& counts = detail::device().recorder.counts();
    CHECK(counts.lag_waits == 1);   // Swap 2 ran frame 1; Swap 1 had nothing to wait for
    stop_recorder();                // on the recording thread: it drains
    CHECK(g_frames.size() == 2);
    stop_recorder();                // idempotent
    CHECK(g_frames.size() == 2);
}

TEST_CASE("M18-D10: the recorder's counts are the front's own, published to other threads once a Swap") {
    // Every packet counts on the front, which is the counts' only writer, so they are plain integers there; the log
    // lines another thread formats (stop_recorder at exit) read the copy each Swap publishes.
    D3dFixture f;
    create_jsrf_device();
    const detail::Recorder& recorder = detail::device().recorder;
    D3DDevice_Swap(0);
    const detail::Recorder::Counts at_swap = recorder.published_counts();
    CHECK(at_swap.packets == recorder.counts().packets);
    draw_colored(5, 0xFFFFFFFF, 0);
    CHECK(recorder.counts().packets > at_swap.packets);
    CHECK(recorder.published_counts().packets == at_swap.packets);   // not yet: no Swap since
    detail::Recorder::Counts seen{};
    std::thread other([&] { seen = recorder.published_counts(); });
    other.join();
    CHECK(seen.packets == at_swap.packets);
    D3DDevice_Swap(0);
    CHECK(recorder.published_counts().packets == recorder.counts().packets);
    CHECK(recorder.published_counts().bytes == recorder.counts().bytes);
}

TEST_CASE("M18-D4.4: in deferred mode a deleted vertex shader's state lives until its retire packet has run") {
    // Frame N's draw packets name the shader's state, and DeleteVertexShader in frame N retires it through the ring:
    // the back must still find it when it runs frame N during Swap N+1, so it is freed only then (spec M18-D4.4, D4.9).
    // If DeleteVertexShader freed it at once, the deferred back would read freed memory, which could still hold the
    // same bytes; so this counts the states' destructions instead of comparing frames.
    for (const RecorderMode mode : {RecorderMode::Inline, RecorderMode::Deferred, RecorderMode::Thread}) {
        INFO(int(mode));
        ModeScope scope(mode, 1u << 20);
        D3dFixture f;
        create_jsrf_device();
        set_gpu_vertex_recording(true);
        const DWORD shader = create_vs144_like_shader();
        const ShaderVertex sv[3] = {{{0, 0, 0}, {0, 0, 1}, {0, 0}}, {{1, 0, 0}, {0, 0, 1}, {1, 0}},
                                    {{0, 1, 0}, {0, 0, 1}, {0, 1}}};
        D3DDevice_SetVertexShader(shader);
        D3DDevice_DrawVerticesUP(4, 3, g_as<BYTE>(sv), sizeof(ShaderVertex));   // frame 1 names the state
        D3DDevice_SetVertexShader(0x042);
        const uint64_t destroyed = detail::VertexShaderState::destroyed();
        D3DDevice_DeleteVertexShader(shader);
        if (mode == RecorderMode::Inline) {
            CHECK(detail::VertexShaderState::destroyed() == destroyed + 1);   // its packet ran inside the call
            continue;
        }
        CHECK(detail::VertexShaderState::destroyed() == destroyed);
        // Deferred: frame 1's packets, the retire packet among them, wait in the ring. Thread: the retire packet is
        // published with Swap 1's Present, and the thread hands the state back to the front, which frees it at a
        // later Swap or wait: not before Swap 1 returns.
        D3DDevice_Swap(0);
        CHECK(detail::VertexShaderState::destroyed() == destroyed);
        draw_colored(5, 0xFFFFFFFF, 0);
        D3DDevice_Swap(0);   // frame 1 has run by now: the draw, then the retire
        CHECK(detail::VertexShaderState::destroyed() == destroyed + 1);
        CHECK(g_frames.size() >= 1);
    }
}

TEST_CASE("M18-D4.6: the faults line counts heap allocations from the frame 600 the back produced, whatever its lag") {
    // Spec M18-D0 rule 5 holds the back's heap allocations after frame 600 to 0. The back is a frame behind the front
    // in deferred mode (and up to one in thread mode), so a baseline taken at the front's Swap 600 would count the
    // fallbacks of the back's frames 599 and 600 as later ones. The back takes it when it produces frame 600.
    for (const RecorderMode mode : {RecorderMode::Deferred, RecorderMode::Thread}) {
        INFO(int(mode));
        ModeScope scope(mode, 8u << 20);
        D3dFixture f;
        D3DPRESENT_PARAMETERS p = jsrf_present_parameters();
        p.FullScreen_PresentationInterval = kPresentIntervalImmediate;   // no vblank wait: 600 frames at once
        xmem::GuestAddr device = 0;
        REQUIRE(Direct3D_CreateDevice(0, 1, 0, 0x40, g(&p), g(&device)) == kS_OK);
        set_gpu_vertex_recording(true);
        const DWORD shader = create_vs144_like_shader();
        const ShaderVertex sv[3] = {{{0, 0, 0}, {0, 0, 1}, {0, 0}}, {{1, 0, 0}, {0, 0, 1}, {1, 0}},
                                    {{0, 1, 0}, {0, 0, 1}, {0, 1}}};
        // More NV2A draws than either of the vertex pool's classes holds (320 and 1,216 slots), so a frame of them
        // makes the back fall back to the heap.
        auto heavy_frame = [&] {
            D3DDevice_SetVertexShader(shader);
            for (int i = 0; i < 1300; ++i) D3DDevice_DrawVerticesUP(4, 3, g_as<BYTE>(sv), sizeof(ShaderVertex));
            D3DDevice_Swap(0);
        };
        for (int frame = 1; frame < 600; ++frame) D3DDevice_Swap(0);
        const detail::Recorder& recorder = detail::device().recorder;
        const uint64_t before = detail::vertex_draw_pool().stats().heap_fallbacks;
        heavy_frame();        // frame 600; at its Swap the back produces frame 599
        D3DDevice_Swap(0);    // frame 601; the back produces frame 600, its fallbacks among them
        REQUIRE(detail::vertex_draw_pool().stats().heap_fallbacks > before);   // the premise
        CHECK(recorder.pool_fallbacks_after_frame_600() == 0);
        heavy_frame();        // frame 602, which the back has produced by the end of Swap 603
        D3DDevice_Swap(0);
        CHECK(recorder.pool_fallbacks_after_frame_600() > 0);
    }
}

TEST_CASE("M18-D4.3: stop_recorder off the front's thread only logs: it runs no packet the front still produces") {
    // Both hosts call stop_recorder on the render thread at exit, while the game thread may still be producing (and, in
    // deferred mode, consuming) packets: a second consumer of the single-consumer ring would race. The front is found
    // by the thread that called CreateDevice, on every platform (spec M18-D4.3's teardown row).
    ModeScope scope(RecorderMode::Deferred, 1u << 20);
    D3dFixture f;
    create_jsrf_device();
    draw_colored(5, 0xFFFFFFFF, 0);
    D3DDevice_Swap(0);
    draw_colored(5, 0xFF000000, 0);
    const detail::Recorder& recorder = detail::device().recorder;
    const uint64_t consumed = recorder.ring_consumed();
    REQUIRE(recorder.ring_pending() != 0);   // frame 1's packets and frame 2's draw wait in the ring
    std::thread other([] { stop_recorder(); });
    other.join();
    CHECK(recorder.ring_consumed() == consumed);
    CHECK(g_frames.empty());
    stop_recorder();   // the front's own call drains
    CHECK(recorder.ring_pending() == 0);
    CHECK(g_frames.size() == 1);   // frame 1; frame 2 has no Present yet
}

TEST_CASE("M18-D4.2: a full 64 KiB ring runs the back at room waits, and a packet over half of it runs inline") {
    // 300 draws of 64 vertices: about 1.2 KiB a draw packet, several rings' worth in one frame.
    auto many_draws = [](D3dFixture& f) {
        create_jsrf_device();
        D3DDevice_SetVertexShader(0x042);
        std::vector<ColorVertex> v(64);
        for (int draw = 0; draw < 300; ++draw) {
            for (size_t i = 0; i < v.size(); ++i)
                v[i] = {float(i), float(draw), 0.5f, uint32_t(0xFF000000u | uint32_t(draw * 977 + int(i)))};
            f.set_render_state(61, uint32_t(draw & 0xFF));   // a snapshot every draw
            D3DDevice_DrawVerticesUP(5, 63, test_support::GuestCopy<const BYTE>(reinterpret_cast<const BYTE*>(v.data()),
                                                                                v.size() * sizeof(ColorVertex)),
                                     sizeof(ColorVertex));
        }
        D3DDevice_Swap(0);
        // One draw of 3,000 vertices: 47 KiB of vertex bytes, over half the ring.
        std::vector<ColorVertex> big(3000);
        for (size_t i = 0; i < big.size(); ++i) big[i] = {float(i % 640), float(i / 640), 0.5f, uint32_t(i * 2654435761u)};
        D3DDevice_DrawVerticesUP(4, 3000, test_support::GuestCopy<const BYTE>(reinterpret_cast<const BYTE*>(big.data()),
                                                                              big.size() * sizeof(ColorVertex)),
                                 sizeof(ColorVertex));
        D3DDevice_Swap(0);
        const detail::Recorder::Counts& counts = detail::device().recorder.counts();
        if (detail::device().recorder.mode() != RecorderMode::Inline) {
            CHECK(counts.oversize == 1);
            if (detail::device().recorder.mode() == RecorderMode::Deferred) CHECK(counts.room_waits > 0);
        }
    };
    const auto inline_frames = frames_of(RecorderMode::Inline, 0, many_draws);
    REQUIRE(inline_frames.size() == 2);
    CHECK(frames_of(RecorderMode::Deferred, 64u << 10, many_draws) == inline_frames);
    // Thread mode waits for room only when the recorder thread falls behind, which depends on timing; the frames do
    // not.
    CHECK(frames_of(RecorderMode::Thread, 64u << 10, many_draws) == inline_frames);
}

TEST_CASE("M18-D4.3: PLANTED: a snapshot packet that keeps a pointer into the shadows makes deferred differ") {
    auto changing_state = [](D3dFixture& f) {
        create_jsrf_device();
        detail::device().recorder.plant_unstaged_snapshots(true);   // no effect inline: the back runs inside the call
        // Spec M24-D1: a snapshot packet carries the changed blocks packed at the front of one front buffer. The first
        // packet is the whole snapshot; the next two are each render state 61's one block, at the same bytes, so the
        // second overwrites what the first pointed at.
        draw_colored(5, 0xFFFFFFFF, 2);
        f.set_render_state(61, 0x10);
        draw_colored(5, 0xFFFFFFFF, 0);
        f.set_render_state(61, 0x80);   // the front changes the bytes the first snapshot pointed at
        draw_colored(5, 0xFFFFFFFF, 1);
        D3DDevice_Swap(0);
    };
    const auto inline_frames = frames_of(RecorderMode::Inline, 0, changing_state);
    REQUIRE(inline_frames.size() == 1);
    CHECK(frames_of(RecorderMode::Deferred, 1u << 20, changing_state) != inline_frames);
}

TEST_CASE("M18-D4.1: an entry from another thread counts one foreign entry; the vblank rows are exempt") {
    D3dFixture f;
    create_jsrf_device();
    uintptr_t low = 0, high = 0;
    if (!xplat_thread_host_stack_range(&low, &high)) {
        MESSAGE("this platform cannot tell a thread's host stack: no entry check");
        return;
    }
    D3DDevice_SetShaderConstantMode(0);   // on the front's thread: not counted
    const uint64_t before = foreign_entries();
    std::thread other([] {
        D3DDevice_SetShaderConstantMode(0);
        D3DDevice_BlockUntilVerticalBlank();   // exempt
    });
    other.join();
    CHECK(foreign_entries() == before + 1);
    D3DDevice_SetShaderConstantMode(0);
    CHECK(foreign_entries() == before + 1);
}

TEST_CASE("M19-D2: a thread the front is handed to enters without a foreign entry, until the front is given back") {
    // jsrf-native's serial draw thread runs the game thread's draw job on a worker while the game thread waits: the
    // worker takes the front for the job and restores it after.
    D3dFixture f;
    create_jsrf_device();
    uintptr_t low = 0, high = 0;
    if (!xplat_thread_host_stack_range(&low, &high)) {
        MESSAGE("this platform cannot tell a thread's host stack: no entry check");
        return;
    }
    const uint64_t before = foreign_entries();
    std::thread worker([] {
        const FrontOwner owner = take_front();
        D3DDevice_SetShaderConstantMode(0);   // the front now: not counted
        restore_front(owner);
        D3DDevice_SetShaderConstantMode(0);   // given back: counted
    });
    worker.join();
    CHECK(foreign_entries() == before + 1);
    D3DDevice_SetShaderConstantMode(0);   // the creator is the front again: not counted
    CHECK(foreign_entries() == before + 1);
}

namespace {
int g_hook_calls = 0;
bool g_hook_hands_front = false;
bool foreign_hook() {
    ++g_hook_calls;
    if (g_hook_hands_front) take_front();   // the overlapped draw's join gives the caller the front
    return g_hook_hands_front;
}
}  // namespace

TEST_CASE("M19-D4: a foreign entry calls the hook; one it hands the front to is joined, one it declines is foreign") {
    D3dFixture f;
    create_jsrf_device();
    uintptr_t low = 0, high = 0;
    if (!xplat_thread_host_stack_range(&low, &high)) {
        MESSAGE("this platform cannot tell a thread's host stack: no entry check");
        return;
    }
    const FrontOwner creator = this_thread_as_front();
    CHECK(creator.known);
    CHECK(creator.stack_low == low);
    CHECK(creator.stack_high == high);
    const uint64_t foreign_before = foreign_entries();
    const uint64_t joined_before = joined_entries();
    set_foreign_entry_hook(&foreign_hook);
    g_hook_calls = 0;
    std::thread worker([] {
        g_hook_hands_front = false;
        D3DDevice_SetShaderConstantMode(0);   // declined: foreign
        g_hook_hands_front = true;
        D3DDevice_SetShaderConstantMode(0);   // handed the front: joined
        D3DDevice_SetShaderConstantMode(0);   // the front now: no hook
    });
    worker.join();
    set_foreign_entry_hook(nullptr);
    restore_front(creator);
    CHECK(g_hook_calls == 2);
    CHECK(foreign_entries() == foreign_before + 1);
    CHECK(joined_entries() == joined_before + 1);
    D3DDevice_SetShaderConstantMode(0);   // the creator is the front again
    CHECK(foreign_entries() == foreign_before + 1);
}

TEST_CASE("M18-D4.6: in thread mode the recorder is boosted around the FrameQueue's calls and the front's waits") {
    ModeScope scope(RecorderMode::Thread, 1u << 20);
    D3dFixture f;
    create_jsrf_device();
    for (int frame = 0; frame < 3; ++frame) {
        draw_colored(5, 0xFFFFFFFF, 0);
        D3DDevice_Swap(0);
    }
    stop_recorder();   // the front waits until the thread has run every packet
    const detail::Recorder& recorder = detail::device().recorder;
    // Each frame's acquire and push, and the front's lag waits; overlapping raises count once.
    CHECK(recorder.boosts() > 0);
    CHECK(recorder.handshake_counts().check_points > 0);
    CHECK(recorder.handshake_counts().lost_wakes == 0);
    CHECK(g_frames.size() == 3);
}
