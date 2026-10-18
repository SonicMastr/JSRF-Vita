// Plan Task 29: scenes, targets and clears on the device (spec M17-D2, D3, D4, D4a), checked against the libgxm shim.
//
// The code under test is libs/rhi/src/gxm/m17/vita/scene_vita.cpp. The tests build a Device by hand the way Task 26 will
// (scene_fixture.h), drive the scene runner with PassPlans (some made by the real planner, plan_passes) and read what libgxm
// was asked to do from the shim's recording: the call names and arguments, and the copies of the surfaces handed to
// sceGxmBeginScene.
#include "scene_fixture.h"

using namespace scene_test;

// ---- scenes -------------------------------------------------------------------------------------------------------

GXM_TEST("BeginScene and EndScene pair up; each scene ends with {vertex_word, next} and {word, next}, then submitted = next++") {
    shim_reset();
    SceneWorld world;
    std::string err;
    require(world.scenes->begin_scene(first_use_plan(), err), "begin: " + err);
    require(world.scenes->in_scene() && world.device.serials.next == 1 && world.device.serials.submitted == 0,
            "no serial is spent before the scene ends");
    require(!world.scenes->begin_scene(first_use_plan(), err) && contains(err, "already open"), "a second begin is refused");
    require(shim_count("sceGxmBeginScene") == 1, "and does not reach libgxm");
    require(world.scenes->end_scene(err), "end: " + err);
    require(!world.scenes->in_scene(), "closed");
    require(world.device.serials.submitted == 1 && world.device.serials.next == 2, "submitted = next++");
    require(!world.scenes->end_scene(err) && contains(err, "no scene"), "an end without a begin is refused");
    require(shim_count("sceGxmEndScene") == 1, "and does not reach libgxm");

    require(world.scenes->begin_scene(first_use_plan(1), err) && world.scenes->end_scene(err), "a second scene: " + err);
    require(world.device.serials.submitted == 2 && world.device.serials.next == 3, "the next serial");

    const std::vector<size_t> begins = find_all("sceGxmBeginScene");
    const std::vector<size_t> ends = find_all("sceGxmEndScene");
    require(begins.size() == 2 && ends.size() == 2 && begins[0] < ends[0] && ends[0] < begins[1] && begins[1] < ends[1],
            "begin, end, begin, end");
    const volatile unsigned int* word = world.device.serials.word;
    const volatile unsigned int* vertex_word = world.device.serials.vertex_word;
    for (size_t i = 0; i < 2; ++i) {
        const GxmCall& end = shim_calls()[ends[i]];
        // Spec M17-D5a item 4: the vertex notification, with the same serial, tells when the frame arenas are free.
        const SceGxmNotification vertex = blob_as<SceGxmNotification>(end, 1);
        require(vertex.address == vertex_word && vertex.value == i + 1, "the vertex notification is {vertex_word, serial}");
        const SceGxmNotification fragment = blob_as<SceGxmNotification>(end, 2);
        require(fragment.address == word && fragment.value == i + 1, "the fragment notification is {word, serial}");
    }
    require(shim_pending_fragment() == 2 && shim_pending_vertex() == 2, "two notifications of each kind queued");
    require(shim_complete_vertex(2) == 2 && *vertex_word == 2 && *word == 0, "the vertex word moves on its own");
    require(shim_complete_fragment(2) == 2 && *word == 2, "the GPU finishes both: the word holds the newest serial");

    const GxmCall& begin = shim_calls()[begins[0]];
    require(begin.args[1] == 0 && begin.args[3] == 0 && begin.args[4] == 0 && begin.args[5] == 0,
            "no flags, no valid region, no sync objects");
    require(shim_find("sceGxmFinish") == SIZE_MAX, "sceGxmFinish only at teardown (M17-D2)");
    world.close();
    require_clean();
}

GXM_TEST("a scene is begun on the render target of its size, with the surfaces of its pass") {
    shim_reset();
    SceneWorld world;
    std::string err;
    require(world.scenes->begin_scene(first_use_plan(), err) && world.scenes->end_scene(err), err);
    const GxmCall& begin = shim_calls()[shim_find("sceGxmBeginScene")];
    require(begin.args[2] == reinterpret_cast<uint64_t>(world.device.sizes[0].target), "the 640x480 render target");
    const SceGxmColorSurface color = scene_color(0);
    require(sceGxmColorSurfaceGetData(&color) == world.device.back_color.base, "the back buffer's colour");
    const SceGxmDepthStencilSurface depth = scene_depth(0);
    require(sceGxmDepthStencilSurfaceIsEnabled(&depth) && sceGxmDepthStencilSurfaceGetFormat(&depth) == SCE_GXM_DEPTH_STENCIL_FORMAT_DF32_S8 &&
                depth.depthData == world.device.back_depth.memory.base && depth.stencilData != nullptr,
            "the back buffer's DF32_S8 surface, with depth and stencil data");
    // A plan for a size nobody created cannot begin.
    PassPlan odd = first_use_plan();
    odd.surface.color = 9;
    odd.surface.w = 300;
    odd.surface.h = 200;
    odd.surface.scratch = true;
    require(!world.scenes->begin_scene(odd, err) && contains(err, "colour target 9"), "an RHI target that does not exist: " + err);
    world.close();
    require_clean();
}

GXM_TEST("force-load and force-store follow Task 10's plans") {
    shim_reset();
    SceneWorld world;
    std::string err;
    // Frame 1: the back buffer clears both planes and draws with the depth test: a first scene that stores (no load).
    // Frame 2: it draws with the depth test and no clear: it needs history, loads what frame 1 stored, and stores again.
    // Frame 3: a pass without depth work: it neither loads nor stores.
    // The plans are the planner's (plan_passes), the scenes the runner's.
    rhi::ClearOp clear_all;
    clear_all.color = clear_all.depth = clear_all.stencil = true;
    rhi::DrawCall depth_draw;
    depth_draw.pipeline.depth_enable = true;
    depth_draw.count = 3;
    rhi::DrawCall plain_draw;
    plain_draw.count = 3;

    SurfaceHistory history;
    std::vector<PassPlan> expected;
    for (int frame_number = 1; frame_number <= 3; ++frame_number) {
        rhi::FrameList frame;
        frame.begin_frame(uint64_t(frame_number));
        frame.begin_pass(rhi::Target::Backbuffer, frame_number == 1 ? clear_all : rhi::ClearOp{});
        frame.draw(frame_number == 3 ? plain_draw : depth_draw);
        frame.end_pass();
        frame.present();
        const std::vector<PassPlan> plans = plan_passes(frame, history);
        require(plans.size() == 1, "one pass");
        expected.push_back(plans[0]);
        world.scenes->begin_frame();
        require(world.scenes->begin_scene(plans[0], err), "scene " + std::to_string(frame_number) + ": " + err);
        require(world.scenes->end_scene(err), err);
    }
    require(expected[0].store_depth_stencil && !expected[0].load_depth_stencil, "the planner: frame 1 stores, no load");
    require(expected[1].store_depth_stencil && expected[1].load_depth_stencil, "the planner: frame 2 loads and stores");
    require(!expected[2].store_depth_stencil && !expected[2].load_depth_stencil, "the planner: frame 3 neither");
    for (size_t scene = 0; scene < 3; ++scene) {
        const SceGxmDepthStencilSurface depth = scene_depth(scene);
        require((sceGxmDepthStencilSurfaceGetForceLoadMode(&depth) == SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_ENABLED) ==
                    expected[scene].load_depth_stencil,
                "scene " + std::to_string(scene) + ": force load follows the plan");
        require((sceGxmDepthStencilSurfaceGetForceStoreMode(&depth) == SCE_GXM_DEPTH_STENCIL_FORCE_STORE_ENABLED) ==
                    expected[scene].store_depth_stencil,
                "scene " + std::to_string(scene) + ": force store follows the plan");
    }
    require(world.device.back_depth.stored && world.device.back_depth.written, "the device's own flags followed");
    world.close();
    require_clean();
}

GXM_TEST("a force-load of depth that no scene stored is refused, naming the pass, before libgxm is asked") {
    shim_reset();
    SceneWorld world;
    std::string err;
    PassPlan plan = first_use_plan(4);
    plan.load_depth_stencil = true;
    plan.depth_work = true;
    require(!world.scenes->begin_scene(plan, err), "refused");
    require(contains(err, "pass 4") && contains(err, "no scene stored"), "the message names the pass and the rule: " + err);
    require(shim_count("sceGxmBeginScene") == 0 && !world.scenes->in_scene(), "libgxm was not asked and no scene is open");
    require(world.device.serials.next == 1, "no serial was spent");
    world.close();
    require_clean();
}

GXM_TEST("a first use with nothing to clear the colour is refused, and a scene that does clear it is not") {
    shim_reset();
    SceneWorld world;
    std::string err;
    PassPlan bare = back_buffer_plan(2);
    bare.background_depth = 1.0f;
    bare.background_stencil = uint8_t(0);
    require(!world.scenes->begin_scene(bare, err) && contains(err, "pass 2") && contains(err, "colour"), "colour: " + err);
    PassPlan no_depth = first_use_plan(3);
    no_depth.background_depth.reset();
    no_depth.background_stencil.reset();
    require(!world.scenes->begin_scene(no_depth, err) && contains(err, "pass 3") && contains(err, "depth"), "depth: " + err);
    require(world.scenes->begin_scene(first_use_plan(), err), "a first scene with the planner's first-use clears: " + err);
    require(world.device.back_written && world.device.back_depth.written, "the device's first-use flags are set");
    // Once written, a scene need not clear again.
    require(world.scenes->end_scene(err), err);
    PassPlan later = back_buffer_plan(1);
    require(world.scenes->begin_scene(later, err) && world.scenes->end_scene(err), "a later scene without clears: " + err);
    world.close();
    require_clean();
}

GXM_TEST("background depth and stencil are set for leading clears, and reset for the scene after") {
    shim_reset();
    SceneWorld world;
    std::string err;
    PassPlan clearing = first_use_plan();
    clearing.background_depth = 0.25f;
    clearing.background_stencil = uint8_t(7);
    require(world.scenes->begin_scene(clearing, err) && world.scenes->end_scene(err), err);
    // The surface keeps its background between scenes, so a scene without a leading clear must set the defaults again.
    PassPlan plain = back_buffer_plan(1);
    require(world.scenes->begin_scene(plain, err) && world.scenes->end_scene(err), err);
    const SceGxmDepthStencilSurface first = scene_depth(0), second = scene_depth(1);
    require(sceGxmDepthStencilSurfaceGetBackgroundDepth(&first) == 0.25f && sceGxmDepthStencilSurfaceGetBackgroundStencil(&first) == 7,
            "a leading clear of both planes is the background");
    require(sceGxmDepthStencilSurfaceGetBackgroundDepth(&second) == 1.0f && sceGxmDepthStencilSurfaceGetBackgroundStencil(&second) == 0,
            "no leading clear: depth 1, stencil 0");
    require(sceGxmDepthStencilSurfaceGetForceLoadMode(&first) == SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_DISABLED,
            "a background is not a load");
    world.close();
    require_clean();
}

GXM_TEST("a scene drops the previous scene's force modes") {
    shim_reset();
    SceneWorld world;
    std::string err;
    PassPlan storing = first_use_plan();
    storing.depth_work = true;
    storing.store_depth_stencil = true;
    require(world.scenes->begin_scene(storing, err) && world.scenes->end_scene(err), err);
    PassPlan loading = back_buffer_plan(1);
    loading.depth_work = true;
    loading.load_depth_stencil = true;
    require(world.scenes->begin_scene(loading, err) && world.scenes->end_scene(err), err);
    PassPlan idle = back_buffer_plan(2);
    require(world.scenes->begin_scene(idle, err) && world.scenes->end_scene(err), err);
    const SceGxmDepthStencilSurface s0 = scene_depth(0), s1 = scene_depth(1), s2 = scene_depth(2);
    require(sceGxmDepthStencilSurfaceGetForceStoreMode(&s0) == SCE_GXM_DEPTH_STENCIL_FORCE_STORE_ENABLED &&
                sceGxmDepthStencilSurfaceGetForceLoadMode(&s0) == SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_DISABLED,
            "scene 0 stores");
    require(sceGxmDepthStencilSurfaceGetForceLoadMode(&s1) == SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_ENABLED &&
                sceGxmDepthStencilSurfaceGetForceStoreMode(&s1) == SCE_GXM_DEPTH_STENCIL_FORCE_STORE_DISABLED,
            "scene 1 loads");
    require(sceGxmDepthStencilSurfaceGetForceLoadMode(&s2) == SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_DISABLED &&
                sceGxmDepthStencilSurfaceGetForceStoreMode(&s2) == SCE_GXM_DEPTH_STENCIL_FORCE_STORE_DISABLED,
            "scene 2 neither");
    world.close();
    require_clean();
}

GXM_TEST("the scene state shadow forgets the viewport, region clip and reservations, and keeps programs and textures") {
    shim_reset();
    SceneWorld world;
    std::string err;
    BoundState state;
    state.vertex_program = 11;
    state.fragment_program = 12;
    state.texture[0] = 33;
    state.vertex_default_values = 5;
    world.shadow.apply(world.shadow.diff(state));
    require(world.scenes->begin_scene(first_use_plan(), err), err);
    const Delta delta = world.shadow.diff(state);
    require(any(delta.changed & Field::VertexDefault) && any(delta.changed & Field::Viewport) &&
                any(delta.changed & Field::RegionClip) && !any(delta.changed & Field::VertexProgram) &&
                !any(delta.changed & texture_field(0)),
            "BeginScene resets the viewport, region clip and default-buffer reservations only (M17-D4)");
    require(world.scenes->end_scene(err), err);
    world.close();
    require_clean();
}

// ---- clears -------------------------------------------------------------------------------------------------------

GXM_TEST("clear draws happen in command order with the full-target viewport") {
    shim_reset();
    SceneWorld world;
    ClearProgramSet programs(world.device);
    TestSlot slot;
    std::string err;
    require(world.scenes->begin_scene(first_use_plan(), err), err);
    const size_t after_begin = shim_calls().size();

    // First a colour clear (R,G,B,A = 255, 128, 1, 64), then a clear of depth and stencil (z 0.25, ref 5).
    const ClearDraw colour = clear_draw(640, 480, true, false, false, 1.0f, 0, 255, 128, 1, 64);
    const ClearDraw depth_stencil = clear_draw(640, 480, false, true, true, 0.25f, 5);
    require(world.scenes->draw_clear(colour, programs.programs(), slot, err), "colour clear: " + err);
    require(world.scenes->draw_clear(depth_stencil, programs.programs(), slot, err), "depth+stencil clear: " + err);
    require(world.scenes->end_scene(err), err);

    const std::vector<size_t> draws = find_all("sceGxmDraw");
    require(draws.size() == 2 && draws[0] > after_begin && draws[0] < draws[1], "two draws, in order");
    require(slot.reserved.size() == 2, "each clear took three vertices from the frame slot");
    require(slot.calls_at_reserve[0] <= draws[0] && slot.calls_at_reserve[1] <= draws[1] &&
                slot.calls_at_reserve[1] > draws[0],
            "the vertices are written before their draw, in command order");

    // The vertex data: an oversized triangle, w = 1, z = the clear's z, the colour as byte/255.
    for (int k = 0; k < 2; ++k) {
        const ClearVertex* v = slot.reserved[size_t(k)];
        const float z = k == 0 ? 1.0f : 0.25f;
        require(v[0].position[0] == -1 && v[0].position[1] == -1 && v[1].position[0] == 3 && v[1].position[1] == -1 &&
                    v[2].position[0] == -1 && v[2].position[1] == 3,
                "one triangle that covers the clip square");
        for (int i = 0; i < 3; ++i) require(v[i].position[2] == z && v[i].position[3] == 1.0f, "z = op.z exactly, w = 1");
    }
    const ClearVertex* red = slot.reserved[0];
    for (int i = 0; i < 3; ++i)
        require(red[i].colour[0] == 255.0f / 255.0f && red[i].colour[1] == 128.0f / 255.0f && red[i].colour[2] == 1.0f / 255.0f &&
                    red[i].colour[3] == 64.0f / 255.0f,
                "colour is exactly byte / 255");

    // The calls around each draw.
    for (int k = 0; k < 2; ++k) {
        const size_t from = k == 0 ? after_begin : draws[0] + 1;
        const size_t to = draws[size_t(k)];
        const auto called = [&](const char* name) {
            const size_t at = shim_find(name, from);
            require(at != SIZE_MAX && at < to, std::string(name) + " before draw " + std::to_string(k));
            return shim_calls()[at];
        };
        require(called("sceGxmSetVertexProgram").args[1] == reinterpret_cast<uint64_t>(programs.vertex), "clear vertex program");
        require(called("sceGxmSetFragmentProgram").args[1] == reinterpret_cast<uint64_t>(programs.fragment), "clear fragment program");
        const GxmCall& stream = called("sceGxmSetVertexStream");
        require(stream.args[1] == 0 && stream.args[2] == reinterpret_cast<uint64_t>(slot.reserved[size_t(k)]), "stream 0 is the slot's vertices");
        const GxmCall& viewport = called("sceGxmSetViewport");
        require(shim_arg_float(viewport, 1) == 320.0f && shim_arg_float(viewport, 2) == 320.0f &&
                    shim_arg_float(viewport, 3) == 240.0f && shim_arg_float(viewport, 4) == -240.0f &&
                    shim_arg_float(viewport, 5) == 0.0f && shim_arg_float(viewport, 6) == 1.0f,
                "the full-target viewport with z offset 0 and z scale 1 (M17-D4a)");
        const GxmCall& clip = called("sceGxmSetRegionClip");
        require(uint32_t(clip.args[1]) == kRegionClipOutside && clip.args[2] == 0 && clip.args[3] == 0 && clip.args[4] == 639 && clip.args[5] == 479,
                "the whole target, inclusive");
        require(called("sceGxmSetCullMode").args[1] == SCE_GXM_CULL_NONE, "cull off");
        require(called("sceGxmSetFrontPolygonMode").args[1] == SCE_GXM_POLYGON_MODE_TRIANGLE_FILL, "FILL");
        require(called("sceGxmSetFrontDepthFunc").args[1] == SCE_GXM_DEPTH_FUNC_ALWAYS, "depth ALWAYS");
        const GxmCall& draw = shim_calls()[to];
        require(draw.args[1] == SCE_GXM_PRIMITIVE_TRIANGLES && draw.args[2] == SCE_GXM_INDEX_FORMAT_U16 &&
                    draw.args[3] == reinterpret_cast<uint64_t>(world.device.sequential_indices.base) && draw.args[4] == 3,
                "three indices 0, 1, 2 from the static sequential buffer");
    }
    // The colour clear writes colour only; the depth+stencil clear writes depth and stencil with the fragment program off.
    {
        const size_t colour_end = draws[0];
        const size_t at_write = shim_find("sceGxmSetFrontDepthWriteEnable", after_begin);
        require(at_write < colour_end && shim_calls()[at_write].args[1] == SCE_GXM_DEPTH_WRITE_DISABLED, "no depth write");
        const size_t enable = shim_find("sceGxmSetFrontFragmentProgramEnable", after_begin);
        require(enable < colour_end && shim_calls()[enable].args[1] == SCE_GXM_FRAGMENT_PROGRAM_ENABLED, "fragment program on");
        const GxmCall& stencil = shim_calls()[shim_find("sceGxmSetFrontStencilFunc", after_begin)];
        require(stencil.args[1] == SCE_GXM_STENCIL_FUNC_ALWAYS && stencil.args[2] == SCE_GXM_STENCIL_OP_KEEP &&
                    stencil.args[3] == SCE_GXM_STENCIL_OP_KEEP && stencil.args[4] == SCE_GXM_STENCIL_OP_KEEP &&
                    stencil.args[5] == 0 && stencil.args[6] == 0,
                "a colour clear leaves the stencil alone: KEEP and masks 0");
    }
    {
        const size_t write = shim_find("sceGxmSetFrontDepthWriteEnable", draws[0] + 1);
        require(write < draws[1] && shim_calls()[write].args[1] == SCE_GXM_DEPTH_WRITE_ENABLED, "depth write on");
        const size_t enable = shim_find("sceGxmSetFrontFragmentProgramEnable", draws[0] + 1);
        require(enable < draws[1] && shim_calls()[enable].args[1] == SCE_GXM_FRAGMENT_PROGRAM_DISABLED,
                "the fragment program is disabled when only depth and stencil are cleared");
        const size_t func = shim_find("sceGxmSetFrontStencilFunc", draws[0] + 1);
        const GxmCall& stencil = shim_calls()[func];
        require(stencil.args[1] == SCE_GXM_STENCIL_FUNC_ALWAYS && stencil.args[2] == SCE_GXM_STENCIL_OP_KEEP &&
                    stencil.args[3] == SCE_GXM_STENCIL_OP_KEEP && stencil.args[4] == SCE_GXM_STENCIL_OP_REPLACE &&
                    stencil.args[5] == 0xFF && stencil.args[6] == 0xFF,
                "stencil ALWAYS / REPLACE with mask 0xFF when the clear covers stencil");
        const size_t ref = shim_find("sceGxmSetFrontStencilRef", draws[0] + 1);
        require(ref < draws[1] && shim_calls()[ref].args[1] == 5, "stencil reference = op.s");
    }
    slot.release();
    programs.release();
    world.close();
    require_clean();
}

GXM_TEST("every binding a clear touched is unknown in the shadow afterwards, and the others are not") {
    shim_reset();
    SceneWorld world;
    ClearProgramSet programs(world.device);
    TestSlot slot;
    std::string err;
    BoundState state;
    state.vertex_program = 11;
    state.fragment_program = 12;
    state.stream_base[0] = 100;
    state.stream_base[1] = 200;
    state.vertex_buffer[0] = 300;
    state.fragment_buffer[1] = 400;
    state.texture[0] = 33;
    state.texture[3] = 44;
    state.vertex_default_values = 5;
    state.fragment_default_values = 6;
    world.shadow.apply(world.shadow.diff(state));
    require(world.scenes->begin_scene(first_use_plan(), err), err);
    // BeginScene already dropped the viewport, region clip and reservations; apply them again to see the clear's effect.
    world.shadow.apply(world.shadow.diff(state));
    require(world.shadow.known() == kAllFields || any(world.shadow.known() & Field::VertexProgram), "the draw state is known");
    require(world.scenes->draw_clear(clear_draw(640, 480, true, true, true), programs.programs(), slot, err), err);
    const Field touched = clear_touched_fields();
    require(!any(world.shadow.known() & touched), "nothing the clear touched is still known");
    const Field kept = Field::Stream1 | vertex_buffer_field(0) | fragment_buffer_field(1) | texture_field(0) | texture_field(3);
    require((world.shadow.known() & kept) == kept, "stream 1, user buffer bases and textures were not touched");
    const Delta next = world.shadow.diff(state);
    require(any(next.changed & Field::VertexProgram) && any(next.changed & Field::FragmentProgram) &&
                any(next.changed & Field::Stream0) && any(next.changed & Field::Depth) && any(next.changed & Field::Stencil) &&
                any(next.changed & Field::Cull) && any(next.changed & Field::PolygonMode) &&
                any(next.changed & Field::FragmentEnable) && any(next.changed & Field::Viewport) &&
                any(next.changed & Field::RegionClip),
            "the next draw re-emits all of them");
    require(!any(next.changed & texture_field(0)) && !any(next.changed & Field::Stream1), "and none of the others");
    require(world.scenes->end_scene(err), err);
    slot.release();
    programs.release();
    world.close();
    require_clean();
}

GXM_TEST("a clear fails cleanly outside a scene, without programs and when the slot is full") {
    shim_reset();
    SceneWorld world;
    ClearProgramSet programs(world.device);
    TestSlot slot;
    std::string err;
    const ClearDraw clear = clear_draw(640, 480, true, false, false);
    require(!world.scenes->draw_clear(clear, programs.programs(), slot, err) && contains(err, "no scene"), "outside a scene: " + err);
    require(world.scenes->begin_scene(first_use_plan(), err), err);
    require(!world.scenes->draw_clear(clear, ClearPrograms{}, slot, err) && contains(err, "program"), "no programs: " + err);
    slot.full = true;
    require(!world.scenes->draw_clear(clear, programs.programs(), slot, err) && contains(err, "test slot is full"),
            "the slot's own error comes through: " + err);
    require(shim_count("sceGxmDraw") == 0, "nothing was drawn");
    require(world.scenes->end_scene(err), err);
    slot.release();
    programs.release();
    world.close();
    require_clean();
}

// ---- RHI targets and scratch depth --------------------------------------------------------------------------------

GXM_TEST("a depth-less target passes its scratch DF32_S8 surface with depth and stencil data") {
    shim_reset();
    SceneWorld world;
    std::string err;
    require(world.targets->create_color(9, 256, 256, err), err);
    const uint32_t free_before_scratch = world.targets->free_bytes();
    PassPlan plan;
    plan.surface = SurfaceKey{9, 0, 256, 256, true};
    plan.color_first_use_black = true;
    plan.background_depth = 1.0f;
    plan.background_stencil = uint8_t(0);
    plan.clear_draws.push_back(clear_draw(256, 256, true, false, false));
    plan.clear_draws.back().clear_command = -1;
    require(world.scenes->begin_scene(plan, err), err);
    require(world.scenes->end_scene(err), err);

    const int size_index = find_target_size(world.device, 256, 256);
    require(size_index >= 0, "the 256x256 render target was created with the colour target");
    const TargetSize& size = world.device.sizes[size_t(size_index)];
    const GxmCall& begin = shim_calls()[shim_find("sceGxmBeginScene")];
    require(begin.args[2] == reinterpret_cast<uint64_t>(size.target), "the target of that size");
    const SceGxmDepthStencilSurface depth = scene_depth(0);
    require(sceGxmDepthStencilSurfaceIsEnabled(&depth) && sceGxmDepthStencilSurfaceGetFormat(&depth) == SCE_GXM_DEPTH_STENCIL_FORMAT_DF32_S8,
            "an enabled DF32_S8 surface");
    const DepthLayout layout = depth_target_layout(256, 256);
    require(depth.depthData != nullptr && depth.stencilData == static_cast<uint8_t*>(depth.depthData) + layout.stencil_offset,
            "depth data, and the stencil plane after it");
    const uint8_t* pool = static_cast<const uint8_t*>(world.device.target_pool.base);
    require(static_cast<const uint8_t*>(depth.depthData) >= pool &&
                static_cast<const uint8_t*>(depth.depthData) + layout.bytes <= pool + world.device.target_pool.bytes,
            "inside the target pool");
    require(sceGxmDepthStencilSurfaceGetStrideInSamples(&depth) == 256, "stride in samples");
    require(world.targets->free_bytes() == free_before_scratch - layout.bytes, "the scratch surface took its bytes from the pool");
    require(size.scratch_depth.written && !size.scratch_depth.stored, "written, never stored (no history, M17-D4a)");
    const SceGxmColorSurface color = scene_color(0);
    require(sceGxmColorSurfaceGetData(&color) == world.targets->color(9)->pixels, "the colour target's own memory");
    require(sceGxmDepthStencilSurfaceGetForceLoadMode(&depth) == SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_DISABLED &&
                sceGxmDepthStencilSurfaceGetForceStoreMode(&depth) == SCE_GXM_DEPTH_STENCIL_FORCE_STORE_DISABLED,
            "a scratch surface is never loaded or stored");

    // A second target of the same size shares the scratch surface; another size gets its own.
    require(world.targets->create_color(10, 256, 256, err), err);
    const uint32_t free_before_second = world.targets->free_bytes();
    PassPlan second = plan;
    second.surface.color = 10;
    second.pass_index = 1;
    require(world.scenes->begin_scene(second, err) && world.scenes->end_scene(err), err);
    require(scene_depth(1).depthData == depth.depthData && world.targets->free_bytes() == free_before_second,
            "the same scratch surface, no new bytes");
    require(world.targets->create_color(11, 128, 128, err), err);
    PassPlan other = plan;
    other.surface = SurfaceKey{11, 0, 128, 128, true};
    other.clear_draws[0] = clear_draw(128, 128, true, false, false);
    other.clear_draws[0].clear_command = -1;
    require(world.scenes->begin_scene(other, err) && world.scenes->end_scene(err), err);
    require(scene_depth(2).depthData != depth.depthData, "another size has its own scratch surface");
    world.close();
    require_clean();
}

GXM_TEST("an RHI target with a depth texture passes that depth surface, and its history is its own") {
    shim_reset();
    SceneWorld world;
    std::string err;
    require(world.targets->create_color(20, 640, 480, err), err);
    require(world.targets->create_depth(21, 640, 480, err), err);
    PassPlan first;
    first.pass_index = 0;
    first.surface = SurfaceKey{20, 21, 640, 480, false};
    first.depth_work = true;
    first.store_depth_stencil = true;
    first.color_first_use_black = true;
    first.background_depth = 0.5f;
    first.background_stencil = uint8_t(3);
    first.clear_draws.push_back(clear_draw(640, 480, true, false, false));
    first.clear_draws.back().clear_command = -1;
    require(world.scenes->begin_scene(first, err) && world.scenes->end_scene(err), err);
    PassPlan second = first;
    second.pass_index = 1;
    second.store_depth_stencil = false;
    second.load_depth_stencil = true;
    second.background_depth.reset();
    second.background_stencil.reset();
    second.clear_draws.clear();
    require(world.scenes->begin_scene(second, err) && world.scenes->end_scene(err), err);

    const DepthTarget* depth = world.targets->depth(21);
    require(depth != nullptr && depth->depth.written && depth->depth.stored, "the depth target's flags");
    require(!world.device.back_depth.stored && !world.device.back_depth.written, "the back buffer's are untouched");
    const SceGxmDepthStencilSurface s0 = scene_depth(0), s1 = scene_depth(1);
    require(s0.depthData == depth->depth.surface.depthData && s1.depthData == s0.depthData, "that target's depth plane");
    require(sceGxmDepthStencilSurfaceGetBackgroundDepth(&s0) == 0.5f && sceGxmDepthStencilSurfaceGetBackgroundStencil(&s0) == 3,
            "the leading clear's background");
    require(sceGxmDepthStencilSurfaceGetForceStoreMode(&s0) == SCE_GXM_DEPTH_STENCIL_FORCE_STORE_ENABLED &&
                sceGxmDepthStencilSurfaceGetForceLoadMode(&s1) == SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_ENABLED,
            "stored by scene 0, loaded by scene 1");
    // A target is also the sampling storage: the pixels the scene drew are the ones a texture over them samples.
    SceGxmTexture texture;
    const ColorTarget* color = world.targets->color(20);
    require(init_linear_target_texture(color->width, color->height, color->pixels, texture, err), err);
    require(sceGxmTextureGetData(&texture) == color->pixels, "the texture reads the target's pixels");
    world.close();
    require_clean();
}

GXM_TEST("the per-size scenesPerFrame limit is respected: counted, logged once per size, the scene still begins") {
    shim_reset();
    SceneWorld world(8 * kMiB, 2);
    std::string err;
    world.log.clear();   // the 640x480 size's own creation line
    world.scenes->begin_frame();
    for (size_t i = 0; i < 4; ++i)
        require(world.scenes->begin_scene(i == 0 ? first_use_plan(i) : back_buffer_plan(i), err) && world.scenes->end_scene(err),
                "scene " + std::to_string(i) + ": " + err);
    require(shim_count("sceGxmBeginScene") == 4, "every scene was begun (libgxm only makes the CPU wait)");
    require(world.stats.scenes_per_frame_overflows == 2, "scenes 3 and 4 are over the limit of 2 and counted");
    require(world.log.size() == 1 && contains(world.log[0], "640x480") && contains(world.log[0], "scenesPerFrame"),
            "and logged once for the size");
    world.log.clear();
    world.scenes->begin_frame();
    for (size_t i = 0; i < 2; ++i) require(world.scenes->begin_scene(back_buffer_plan(i), err) && world.scenes->end_scene(err), err);
    require(world.stats.scenes_per_frame_overflows == 2 && world.log.empty(), "a new frame starts counting again");
    world.scenes->begin_frame();
    for (size_t i = 0; i < 3; ++i) require(world.scenes->begin_scene(back_buffer_plan(i), err) && world.scenes->end_scene(err), err);
    require(world.stats.scenes_per_frame_overflows == 3 && world.log.empty(), "counted again, but logged only the first time");

    // The count is per size: a 256x256 target has a limit of its own.
    require(world.targets->create_color(30, 256, 256, err), err);
    PassPlan small = first_use_plan();
    small.surface = SurfaceKey{30, 0, 256, 256, true};
    small.clear_draws[0] = clear_draw(256, 256, true, false, false);
    small.clear_draws[0].clear_command = -1;
    world.scenes->begin_frame();
    require(world.scenes->begin_scene(small, err) && world.scenes->end_scene(err), err);
    require(world.stats.scenes_per_frame_overflows == 3, "one scene on another size is within its limit");
    world.close();
    require_clean();
}

GXM_TEST("the clear scenes of the SDL GPU test: in-pass colour clear, depth+stencil clear keeping colour, first-use black") {
    shim_reset();
    SceneWorld world;
    ClearProgramSet programs(world.device);
    TestSlot slot;
    std::string err;
    // The planner's output for a first frame whose begin clear is nothing and which then clears colour mid-pass (the plan's
    // clear_draws[0] is the first-use black; the mid-pass clear is geometry in command order).
    rhi::FrameList frame;
    frame.begin_frame(1);
    frame.begin_pass(rhi::Target::Backbuffer, rhi::ClearOp{});
    rhi::DrawCall draw;
    draw.count = 3;
    frame.draw(draw);
    rhi::ClearOp mid;
    mid.color = true;
    mid.rgba[0] = 1.0f;
    mid.rgba[1] = 0.5f;
    mid.rgba[2] = 0.0f;
    mid.rgba[3] = 0.25f;
    frame.clear(mid);
    rhi::ClearOp depth_only;
    depth_only.depth = true;
    depth_only.z = 0.75f;
    frame.clear(depth_only);
    frame.end_pass();
    frame.present();
    SurfaceHistory history;
    const std::vector<PassPlan> plans = plan_passes(frame, history);
    require(plans.size() == 1 && plans[0].clear_draws.size() == 3, "first-use black, the colour clear, the depth clear");
    require(world.scenes->begin_scene(plans[0], err), err);
    for (const ClearDraw& clear : plans[0].clear_draws)
        require(world.scenes->draw_clear(clear, programs.programs(), slot, err), err);
    require(world.scenes->end_scene(err), err);
    // Black, opaque: first use. Then the mid-pass clear's bytes: floor(x * 255 + 0.5) / 255.
    require(slot.reserved.size() == 3, "three clear triangles");
    require(slot.reserved[0][0].colour[0] == 0.0f && slot.reserved[0][0].colour[3] == 1.0f, "first use: opaque black");
    require(slot.reserved[1][0].colour[0] == 1.0f && slot.reserved[1][0].colour[1] == 128.0f / 255.0f &&
                slot.reserved[1][0].colour[3] == 64.0f / 255.0f,
            "the colour clear stores to_byte(rgba): 0.5 -> 128, 0.25 -> 64");
    require(slot.reserved[2][0].position[2] == 0.75f, "the depth clear's z");
    const std::vector<size_t> enables = find_all("sceGxmSetFrontFragmentProgramEnable");
    require(enables.size() == 3 && shim_calls()[enables[0]].args[1] == SCE_GXM_FRAGMENT_PROGRAM_ENABLED &&
                shim_calls()[enables[1]].args[1] == SCE_GXM_FRAGMENT_PROGRAM_ENABLED &&
                shim_calls()[enables[2]].args[1] == SCE_GXM_FRAGMENT_PROGRAM_DISABLED,
            "the depth-only clear runs no fragment program");
    slot.release();
    programs.release();
    world.close();
    require_clean();
}

GXM_TEST("a full target pool with a parked target behind a submitted scene waits once, for the newest submitted serial") {
    shim_reset();
    SceneWorld world(2 * kMiB);
    std::string err;
    require(world.targets->create_color(1, 640, 480, err), err);
    const uint32_t bytes = world.targets->color(1)->bytes;
    // A real scene ends with serial 1 and the target is parked behind it.
    require(world.scenes->begin_scene(first_use_plan(), err), err);
    world.targets->note_use(1, world.scenes->open_scene_serial());
    require(world.scenes->end_scene(err), err);
    require(world.targets->destroy(1, err) && world.targets->parked_bytes() == bytes, "parked behind serial 1");
    shim_set_auto_complete_on_wait(true);
    require(world.targets->create_color(2, 640, 480, err), "after one wait it fits: " + err);
    require(shim_wait_calls() == 1 && *world.device.serials.word == 1 && world.targets->parked_bytes() == 0,
            "one wait, and the parked bytes were freed");
    const GxmCall& wait = shim_calls()[shim_find("sceGxmNotificationWait")];
    require(blob_as<SceGxmNotification>(wait, 0).value == world.device.serials.submitted, "the wait names the submitted serial");
    world.close();
    require_clean();
}
