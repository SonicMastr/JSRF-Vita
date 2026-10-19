// The libgxm shim tests of plan Task 27: the display queue and the present (spec M17-D13). They drive
// libs/rhi/src/gxm/m17/vita/display_vita.cpp through the recording shim, on a device built by create_device.
#include <algorithm>
#include <cmath>

#include "m17_fixture.h"

using namespace m17test;

namespace {

int fake_profile_start() { return 0; }
void fake_profile_stop() {}
// The Razor CPU frame boundary (xplat::profile_frame, sceRazorCpuSync): where in the shim's call list each one ran.
std::vector<size_t> g_frame_syncs;
void fake_profile_frame() { g_frame_syncs.push_back(shim_calls().size()); }

// The two present programs as Task 30's program cache makes them: registered, then patched by the device's shader
// patcher (the present vertex program reads position float4 at 0 and uv float2 at 16 of a 32-byte vertex).
struct PresentPrograms {
    vita::Device* device = nullptr;
    SceGxmShaderPatcher* patcher = nullptr;
    SceGxmShaderPatcherId vertex_id = nullptr, fragment_id = nullptr;
    SceGxmVertexProgram* vertex = nullptr;
    SceGxmFragmentProgram* fragment = nullptr;

    void make(vita::Device& device_in) {
        device = &device_in;
        patcher = device_in.patcher;
        ShimProgramSpec vertex_spec;
        vertex_spec.type = SCE_GXM_VERTEX_PROGRAM;
        vertex_spec.size_bytes = 64;
        ShimParameter position;
        position.name = "position";
        position.category = SCE_GXM_PARAMETER_CATEGORY_ATTRIBUTE;
        position.component_count = 4;
        position.resource_index = 0;
        ShimParameter uv;
        uv.name = "uv";
        uv.category = SCE_GXM_PARAMETER_CATEGORY_ATTRIBUTE;
        uv.component_count = 4;
        uv.resource_index = 1;
        vertex_spec.parameters = {position, uv};
        ShimProgramSpec fragment_spec;
        fragment_spec.type = SCE_GXM_FRAGMENT_PROGRAM;
        fragment_spec.size_bytes = 64;
        ShimParameter source;
        source.name = "source";
        source.category = SCE_GXM_PARAMETER_CATEGORY_SAMPLER;
        source.component_count = 0;
        fragment_spec.parameters = {source};
        const SceGxmProgram* vertex_gxp = shim_make_program(vertex_spec);
        const SceGxmProgram* fragment_gxp = shim_make_program(fragment_spec);
        require(sceGxmShaderPatcherRegisterProgram(patcher, vertex_gxp, &vertex_id) == SCE_OK &&
                    sceGxmShaderPatcherRegisterProgram(patcher, fragment_gxp, &fragment_id) == SCE_OK,
                "register the present programs");
        SceGxmVertexAttribute attributes[2]{};
        attributes[0].format = SCE_GXM_ATTRIBUTE_FORMAT_F32;
        attributes[0].componentCount = 4;
        attributes[0].offset = 0;
        attributes[0].regIndex = 0;
        attributes[1].format = SCE_GXM_ATTRIBUTE_FORMAT_F32;
        attributes[1].componentCount = 2;
        attributes[1].offset = 16;
        attributes[1].regIndex = 1;
        const SceGxmVertexStream stream{m17::kPresentVertexStride, SCE_GXM_INDEX_SOURCE_INDEX_16BIT};
        require(sceGxmShaderPatcherCreateVertexProgram(patcher, vertex_id, attributes, 2, &stream, 1, &vertex) == SCE_OK,
                "patch the present vertex program");
        require(sceGxmShaderPatcherCreateFragmentProgram(patcher, fragment_id, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
                                                         SCE_GXM_MULTISAMPLE_NONE, nullptr, vertex_gxp, &fragment) == SCE_OK,
                "patch the present fragment program");
    }
    vita::PresentPrograms programs() const { return {vertex, fragment}; }
    void release() {
        if (!patcher) return;
        retire_programs(*device);
        sceGxmShaderPatcherReleaseVertexProgram(patcher, vertex);
        sceGxmShaderPatcherReleaseFragmentProgram(patcher, fragment);
        sceGxmShaderPatcherUnregisterProgram(patcher, vertex_id);
        sceGxmShaderPatcherUnregisterProgram(patcher, fragment_id);
        patcher = nullptr;
    }
    ~PresentPrograms() { release(); }
};

// A display test: a device, started display, and the present programs.
struct DisplayFixture : DeviceFixture {
    PresentPrograms present_programs;
    DisplayFixture() {
        create_ok();
        require(vita::start_display(device, err), "start_display: " + err);
        present_programs.make(device);
    }
    ~DisplayFixture() { present_programs.release(); }
    bool present() { return vita::present(device, present_programs.programs(), stats, err); }
};

// Calls recorded between the n-th sceGxmBeginScene and its sceGxmEndScene, as indices.
struct SceneCalls {
    size_t begin = SIZE_MAX, end = SIZE_MAX;
};
SceneCalls nth_scene(size_t n) {
    SceneCalls scene;
    const std::vector<size_t> begins = find_all("sceGxmBeginScene"), ends = find_all("sceGxmEndScene");
    require(begins.size() > n && ends.size() > n, "scene " + std::to_string(n) + " exists");
    scene.begin = begins[n];
    scene.end = ends[n];
    return scene;
}

std::vector<size_t> calls_between(const char* name, const SceneCalls& scene) {
    std::vector<size_t> found;
    for (size_t index : find_all(name))
        if (index > scene.begin && index < scene.end) found.push_back(index);
    return found;
}

}  // namespace

GXM_TEST("the display-queue callback calls only sceDisplaySetFrameBuf(NEXTFRAME) and sceDisplayWaitSetFrameBuf") {
    DisplayFixture fixture;
    require(fixture.present(), "present: " + fixture.err);
    require(shim_display_pending() == 1, "one entry queued");
    require(shim_pump_display_queue() == 1, "the display thread runs the callback");
    size_t set_frame = 0, wait_frame = 0;
    for (const GxmCall& call : shim_calls()) {
        if (!call.in_display_callback) continue;
        if (call.name == "sceDisplaySetFrameBuf") {
            ++set_frame;
            require(call.args[1] == SCE_DISPLAY_SETBUF_NEXTFRAME, "NEXTFRAME");
            const SceDisplayFrameBuf frame = blob_as<SceDisplayFrameBuf>(call, 0);
            require(frame.base == fixture.device.display[1].memory.base, "the queued display buffer");
            require(frame.pitch == 960 && frame.width == 960 && frame.height == 544 && frame.pixelformat == SCE_DISPLAY_PIXELFORMAT_A8B8G8R8,
                    "960x544 A8B8G8R8, pitch 960");
        } else if (call.name == "sceDisplayWaitSetFrameBuf") {
            ++wait_frame;
        } else {
            require(false, "the callback called " + call.name);
        }
    }
    require(set_frame == 1 && wait_frame == 1, "exactly one flip and one wait");
    require_clean();   // a libgxm call there would be a violation (SCE_GXM_ERROR_INVALID_THREAD)
}

GXM_TEST("a failure in the display callback is reported by the next present") {
    DisplayFixture fixture;
    require(fixture.present(), "first present");
    shim_fail("sceDisplaySetFrameBuf", -1);   // the callback's flip fails (start_display's already ran)
    shim_pump_display_queue();
    require(!fixture.present() && fixture.err.find("display queue callback") != std::string::npos, "reported: " + fixture.err);
}

GXM_TEST("sceGxmPadHeartbeat comes after the last scene and before sceGxmDisplayQueueAddEntry, under Razor") {
    DeviceFixture razor;
    razor.options.razor = true;
    razor.options.profile_start = &fake_profile_start;
    razor.options.profile_stop = &fake_profile_stop;
    razor.options.profile_frame = &fake_profile_frame;
    g_frame_syncs.clear();
    razor.create_ok();
    require(vita::start_display(razor.device, razor.err), razor.err);
    PresentPrograms programs;
    programs.make(razor.device);
    for (int frame = 0; frame < 2; ++frame) {
        shim_pump_display_queue();
        require(vita::present(razor.device, programs.programs(), razor.stats, razor.err), razor.err);
    }
    const std::vector<size_t> beats = find_all("sceGxmPadHeartbeat"), ends = find_all("sceGxmEndScene"),
                              adds = find_all("sceGxmDisplayQueueAddEntry");
    require(beats.size() == 2 && ends.size() == 2 && adds.size() == 2, "one of each per frame");
    for (size_t i = 0; i < 2; ++i) require(ends[i] < beats[i] && beats[i] < adds[i], "end scene, heartbeat, queue entry");
    // M18 T6.0: Razor's CPU capture stops only at sceRazorCpuSync, so each displayed frame makes one, after its last
    // scene and before the heartbeat (the run-d relink's order, notes/2026-10-18-m18-t6-profile.md section 9). The
    // fake records the number of shim calls made before it, so a sync at index k ran after call k-1 and before call k.
    require(g_frame_syncs.size() == 2, "one CPU frame sync per displayed frame");
    for (size_t i = 0; i < 2; ++i) require(ends[i] < g_frame_syncs[i] && g_frame_syncs[i] <= beats[i], "end scene, CPU sync, heartbeat");
    // The heartbeat names the surface being displayed and its sync object (gxm/context.h).
    const vita::DisplayBuffer& first = razor.device.display[1];
    require(shim_calls()[beats[0]].args[1] == pointer_bits(first.sync), "the displayed buffer's sync object");
    require(shim_calls()[beats[0]].args[0] != 0, "and surface");
    programs.release();
    require_clean();
}

GXM_TEST("without Razor there is no heartbeat and no CPU frame sync") {
    g_frame_syncs.clear();
    DeviceFixture plain;
    plain.options.profile_frame = &fake_profile_frame;   // given, but the process is not under Razor
    plain.create_ok();
    require(vita::start_display(plain.device, plain.err), plain.err);
    PresentPrograms programs;
    programs.make(plain.device);
    require(vita::present(plain.device, programs.programs(), plain.stats, plain.err), plain.err);
    require(shim_count("sceGxmPadHeartbeat") == 0 && shim_count("sceGxmDisplayQueueAddEntry") == 1, "queue entry only");
    require(g_frame_syncs.empty(), "no sceRazorCpuSync outside Razor");
    programs.release();
}

GXM_TEST("the display buffers are zeroed once: presenting writes none of their bytes") {
    DisplayFixture fixture;
    for (int frame = 0; frame < 4; ++frame) {
        shim_pump_display_queue();
        require(fixture.present(), fixture.err);
    }
    for (const vita::DisplayBuffer& buffer : fixture.device.display) {
        const uint8_t* bytes = static_cast<const uint8_t*>(buffer.memory.base);
        require(std::all_of(bytes, bytes + buffer.memory.bytes, [](uint8_t b) { return b == 0; }), "still black: the bars are never written");
    }
    require(shim_count("sceKernelAllocMemBlock") == fixture.device.budget.memblocks, "and a present allocates nothing");
}

GXM_TEST("the present draws only the 725x544 rectangle at x=117, bilinear from the 640x480 back buffer") {
    DisplayFixture fixture;
    require(fixture.present(), fixture.err);
    const vita::Device& device = fixture.device;
    const SceneCalls scene = nth_scene(0);

    // One scene, on the 960x544 render target, colour into the next display buffer, with that buffer's sync object.
    const GxmCall& begin = shim_calls()[scene.begin];
    require(begin.args[2] == pointer_bits(device.sizes[1].target) && device.sizes[1].width == 960, "the 960x544 target");
    require(begin.args[4] == 0, "no vertex sync object (reserved)");
    require(begin.args[5] == pointer_bits(device.display[1].sync), "the next display buffer's sync object");
    const SceGxmColorSurface color = blob_as<SceGxmColorSurface>(begin, 6);
    require(std::memcmp(&color, &device.display[1].surface, sizeof color) == 0, "colour surface = display buffer 1");

    // Exactly one draw: six indices of the static quad, TRIANGLES.
    const std::vector<size_t> draws = calls_between("sceGxmDraw", scene);
    require(draws.size() == 1 && shim_count("sceGxmDraw") == 1, "one draw");
    const GxmCall& draw = shim_calls()[draws[0]];
    require(draw.args[1] == SCE_GXM_PRIMITIVE_TRIANGLES && draw.args[2] == SCE_GXM_INDEX_FORMAT_U16, "triangles, 16-bit indices");
    require(draw.args[3] == pointer_bits(device.present_indices) && draw.args[4] == 6, "the six indices of the quad");
    const std::vector<size_t> streams = calls_between("sceGxmSetVertexStream", scene);
    require(streams.size() == 1 && shim_calls()[streams[0]].args[1] == 0 &&
                shim_calls()[streams[0]].args[2] == pointer_bits(device.present_vertices),
            "stream 0 is the quad");
    const std::vector<size_t> textures = calls_between("sceGxmSetFragmentTexture", scene);
    require(textures.size() == 1 && shim_calls()[textures[0]].args[1] == 0 &&
                shim_calls()[textures[0]].args[2] == pointer_bits(&device.present_source),
            "unit 0 is the back buffer");
    require(calls_between("sceGxmSetRegionClip", scene).empty(), "no region clip");

    // The viewport maps the whole 960x544 target: (480, 480, 272, -272) with the depth range 0..1.
    const std::vector<size_t> viewports = calls_between("sceGxmSetViewport", scene);
    require(viewports.size() == 1, "one viewport");
    const GxmCall& viewport = shim_calls()[viewports[0]];
    const float x_offset = shim_arg_float(viewport, 1), x_scale = shim_arg_float(viewport, 2),
               y_offset = shim_arg_float(viewport, 3), y_scale = shim_arg_float(viewport, 4);
    require(x_offset == 480.0f && x_scale == 480.0f && y_offset == 272.0f && y_scale == -272.0f, "viewport (480, 480, 272, -272)");
    require(shim_arg_float(viewport, 5) == 0.5f && shim_arg_float(viewport, 6) == 0.5f, "z offset and scale for depth 0..1");

    // Where the quad lands: the vertices the GPU reads, through that viewport.
    const m17::PresentVertex* vertices = static_cast<const m17::PresentVertex*>(device.present_vertices);
    float min_x = 1e9f, max_x = -1e9f, min_y = 1e9f, max_y = -1e9f;
    for (int i = 0; i < 4; ++i) {
        const float x = x_offset + x_scale * vertices[i].position[0] / vertices[i].position[3];
        const float y = y_offset + y_scale * vertices[i].position[1] / vertices[i].position[3];
        min_x = std::min(min_x, x);
        max_x = std::max(max_x, x);
        min_y = std::min(min_y, y);
        max_y = std::max(max_y, y);
    }
    require(std::fabs(min_x - 117.0f) < 1e-3f && std::fabs(max_x - 842.0f) < 1e-3f, "x from 117 to 842: 725 columns");
    require(std::fabs(min_y) < 1e-3f && std::fabs(max_y - 544.0f) < 1e-3f, "full height");
    const uint16_t* indices = static_cast<const uint16_t*>(device.present_indices);
    for (int i = 0; i < 6; ++i) require(indices[i] < 4, "indices name the four vertices");

    // The source: the 640x480 back buffer, bilinear, clamped, no mips (M17-D13).
    const SceGxmTexture& source = device.present_source;
    require(sceGxmTextureGetWidth(&source) == 640 && sceGxmTextureGetHeight(&source) == 480, "640x480");
    require(sceGxmTextureGetData(&source) == device.back_color.base, "over the back buffer's colour");
    require(sceGxmTextureGetFormat(&source) == SCE_GXM_TEXTURE_FORMAT_A8B8G8R8, "A8B8G8R8");
    require(sceGxmTextureGetMinFilter(&source) == SCE_GXM_TEXTURE_FILTER_LINEAR &&
                sceGxmTextureGetMagFilter(&source) == SCE_GXM_TEXTURE_FILTER_LINEAR,
            "bilinear");
    require(sceGxmTextureGetUAddrMode(&source) == SCE_GXM_TEXTURE_ADDR_CLAMP && sceGxmTextureGetVAddrMode(&source) == SCE_GXM_TEXTURE_ADDR_CLAMP,
            "clamped");
    require(sceGxmTextureGetMipmapCount(&source) <= 1 && sceGxmTextureGetMipFilter(&source) == SCE_GXM_TEXTURE_MIP_FILTER_DISABLED, "no mips");

    // Sticky libgxm state that an earlier scene may have left is set explicitly for the present.
    auto last_arg = [&](const char* name, size_t arg) {
        const std::vector<size_t> found = calls_between(name, scene);
        require(!found.empty(), std::string(name) + " is set in the present scene");
        return shim_calls()[found.back()].args[arg];
    };
    require(last_arg("sceGxmSetCullMode", 1) == SCE_GXM_CULL_NONE, "no cull");
    require(last_arg("sceGxmSetFrontPolygonMode", 1) == SCE_GXM_POLYGON_MODE_TRIANGLE_FILL, "FILL");
    require(last_arg("sceGxmSetFrontDepthFunc", 1) == SCE_GXM_DEPTH_FUNC_ALWAYS, "depth ALWAYS");
    require(last_arg("sceGxmSetFrontDepthWriteEnable", 1) == SCE_GXM_DEPTH_WRITE_DISABLED, "no depth write");
    require(last_arg("sceGxmSetFrontFragmentProgramEnable", 1) == SCE_GXM_FRAGMENT_PROGRAM_ENABLED, "fragment program on");
    require(last_arg("sceGxmSetFrontStencilFunc", 1) == SCE_GXM_STENCIL_FUNC_ALWAYS, "stencil ALWAYS/KEEP");
    require_clean();
}

GXM_TEST("the present scene follows the serial rule: notifications {vertex_word, next} and {word, next}, then submitted = next++") {
    DisplayFixture fixture;
    vita::Device& device = fixture.device;
    for (uint32_t frame = 1; frame <= 3; ++frame) {
        shim_pump_display_queue();
        require(device.serials.next == frame && device.serials.submitted == frame - 1, "before the scene");
        require(fixture.present(), fixture.err);
        require(device.serials.submitted == frame && device.serials.next == frame + 1, "after the scene");
        const GxmCall& end = shim_calls()[nth_scene(frame - 1).end];
        // The present is a frame's last scene: its vertex notification is the frame's arena fence (spec M17-D5a).
        const SceGxmNotification vertex = blob_as<SceGxmNotification>(end, 1);
        require(vertex.address == device.serials.vertex_word && vertex.value == frame, "the vertex notification");
        const SceGxmNotification notification = blob_as<SceGxmNotification>(end, 2);
        require(notification.address == device.serials.word && notification.value == frame, "the fragment notification");
    }
    require(shim_pending_vertex() == 3 && shim_complete_vertex(3) == 3 && *device.serials.vertex_word == 3,
            "the vertex notifications complete in order");
    // The GPU completing the newest serial is what a wait names (never an older one).
    require(shim_pending_fragment() == 3 && shim_complete_fragment(3) == 3 && *device.serials.word == 3, "completes in order");
    require_clean();
}

GXM_TEST("presents rotate through the three display buffers, the entry names the old and new sync objects") {
    DisplayFixture fixture;
    const vita::Device& device = fixture.device;
    const uint32_t expected_new[] = {1, 2, 0, 1};
    uint32_t front = 0;
    for (int frame = 0; frame < 4; ++frame) {
        shim_pump_display_queue();
        require(fixture.present(), fixture.err);
        const GxmCall& add = shim_calls()[find_all("sceGxmDisplayQueueAddEntry").back()];
        require(add.args[0] == pointer_bits(device.display[front].sync) && add.args[1] == pointer_bits(device.display[expected_new[frame]].sync),
                "old = on screen, new = just drawn (frame " + std::to_string(frame) + ")");
        front = expected_new[frame];
    }
    require_clean();
}

GXM_TEST("the 960x544 scene counts against scenesPerFrame, in the one overflow statistic, and the present resets nothing") {
    DisplayFixture fixture;
    vita::Device& device = fixture.device;
    device.sizes[0].scenes_this_frame = 3;   // as if the frame's passes had begun scenes on the back buffer's size
    require(fixture.present(), fixture.err);
    require(fixture.stats.scenes_per_frame_overflows == 0, "1 of 2 on the 960x544 object");
    // The frame start (SceneRunner::begin_frame -> vita::reset_scene_counts) is the only reset: a present leaves the counts.
    require(device.sizes[0].scenes_this_frame == 3 && device.sizes[1].scenes_this_frame == 1, "the present only counts itself");
    shim_pump_display_queue();
    device.sizes[1].scenes_this_frame = 2;   // two scenes already begun on 960x544: the present is the third of 2
    require(fixture.present(), fixture.err);
    require(fixture.stats.scenes_per_frame_overflows == 1, "counted, not refused");
    vita::reset_scene_counts(device);
    require(device.sizes[0].scenes_this_frame == 0 && device.sizes[1].scenes_this_frame == 0, "a new frame counts from zero");
}

GXM_TEST("a failed draw still ends the scene and the serial is consumed") {
    DisplayFixture fixture;
    shim_fail("sceGxmDraw", SCE_GXM_ERROR_DRIVER);
    require(!fixture.present() && fixture.err.find("present draw") != std::string::npos, "reports the draw: " + fixture.err);
    require(shim_count("sceGxmBeginScene") == 1 && shim_count("sceGxmEndScene") == 1, "the scene was ended");
    require(fixture.device.serials.submitted == 1, "the ended scene has its serial");
    require(shim_count("sceGxmDisplayQueueAddEntry") == 0, "nothing queued");
    require(fixture.present(), "and the next present works: " + fixture.err);
    require_clean();
}

GXM_TEST("present and start_display refuse bad calls without touching libgxm") {
    DeviceFixture fixture;
    fixture.create_ok();
    PresentPrograms programs;
    programs.make(fixture.device);
    const size_t calls_before = shim_calls().size();
    require(!vita::present(fixture.device, programs.programs(), fixture.stats, fixture.err) && fixture.err.find("start_display") != std::string::npos,
            "needs start_display: " + fixture.err);
    require(vita::start_display(fixture.device, fixture.err), fixture.err);
    require(!vita::present(fixture.device, vita::PresentPrograms{}, fixture.stats, fixture.err) && fixture.err.find("programs") != std::string::npos,
            "needs programs: " + fixture.err);
    require(shim_count("sceGxmBeginScene") == 0, "no scene for a refused present");
    (void)calls_before;
    programs.release();
}

GXM_TEST("start_display shows the zeroed display buffer 0 and teardown stops scan-out before freeing the buffers") {
    DeviceFixture fixture;
    fixture.create_ok();
    require(vita::start_display(fixture.device, fixture.err), fixture.err);
    const size_t set_frame = shim_find("sceDisplaySetFrameBuf");
    require(set_frame != SIZE_MAX && !shim_calls()[set_frame].in_display_callback, "set by the render thread");
    require(blob_as<SceDisplayFrameBuf>(shim_calls()[set_frame], 0).base == fixture.device.display[0].memory.base, "buffer 0");
    require(shim_find("sceDisplayWaitSetFrameBuf") > set_frame, "and waited for");
    require(fixture.device.display_front == 0 && fixture.device.display_back == 1, "the next present draws into buffer 1");
    require(vita::start_display(fixture.device, fixture.err) && shim_count("sceDisplaySetFrameBuf") == 1, "idempotent");
    vita::destroy_device(fixture.device);
    const std::vector<size_t> sets = find_all("sceDisplaySetFrameBuf");
    require(sets.size() == 2 && shim_calls()[sets[1]].args[0] == 0, "scan-out stopped (a null frame buffer)");
    require(shim_find("sceGxmDisplayQueueFinish") < sets[1] && sets[1] < shim_find("sceKernelFreeMemBlock"), "after the queue drains, before the memory is freed");
    require_clean();
}
