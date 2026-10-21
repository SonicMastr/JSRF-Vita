// Shim tests of plan Task 31: the whole gxm renderer (libs/rhi/src/gxm/m17/vita/renderer_vita.cpp) created through
// rhi::create_gxm_renderer, run on synthetic FrameLists, against the recording libgxm shim (spec M17-D2, D4, D11, D16, D22).
//
// What they pin: the order of a frame's libgxm calls (scenes paired, serials 1, 2, 3 ..., the present last), that nothing
// but teardown finishes the GPU, that a refused bank never reaches sceGxmInitialize, that slots retire by notification and
// a full ring waits once on the newest submitted serial, that a probe copy is waited on before anything can draw into the
// back buffer again, the miss policy end to end (magenta, strict, a missing vertex program) with its miss file, and the
// statistics lines.
#include <algorithm>
#include <set>

#include "m17_fixture.h"
#include "probe_report_stand_in.h"
#include "renderer_fixture.h"

using namespace rhi;
using namespace m17test;
using namespace t31;

namespace {

// The fragment notification a call (sceGxmEndScene's argument 2, a transfer's last) carried.
SceGxmNotification notification_of(const GxmCall& call, size_t arg) { return blob_as<SceGxmNotification>(call, arg); }

// Runs frames through a renderer, failing the test on the first error.
void execute_ok(Backend& renderer, const FrameList& frame) {
    std::string err;
    const bool ok = renderer.execute(frame, err);   // before the message: the order of argument evaluation is unspecified
    require(ok, "frame " + std::to_string(frame.frame_number()) + " failed: " + err);
}

size_t count_named(const char* name, size_t from = 0) {
    size_t n = 0;
    const std::vector<GxmCall>& calls = shim_calls();
    for (size_t i = from; i < calls.size(); ++i) n += calls[i].name == name;
    return n;
}

// The serials of every sceGxmEndScene from index `from` on, in order.
std::vector<uint32_t> end_scene_serials(size_t from = 0) {
    std::vector<uint32_t> serials;
    const std::vector<GxmCall>& calls = shim_calls();
    for (size_t i = from; i < calls.size(); ++i)
        if (calls[i].name == "sceGxmEndScene") serials.push_back(notification_of(calls[i], 2).value);
    return serials;
}

bool starts_with(const std::string& text, const std::string& prefix) { return text.compare(0, prefix.size(), prefix) == 0; }

}  // namespace

GXM_TEST("a bank that is absent, from another build or holding a bad program fails creation before sceGxmInitialize") {
    {
        Rig rig;
        rig.options.gxm_bank_path = rig.miss_path + ".nothing-here";
        std::string err;
        require(!create_gxm_renderer(nullptr, rig.options, err), "an absent bank is refused");
        require(err.find("cannot open") != std::string::npos && err.find(".nothing-here") != std::string::npos,
                "the message names the file: " + err);
    }
    {
        Rig rig;   // another build's emitters: the identity in the header differs
        rig.bank.identity.emitter_sha256[3] ^= 0xFF;
        require(!rig.create(), "a bank of another build is refused");
        require(rig.err.find("refused") != std::string::npos, "the message says refused: " + rig.err);
    }
    {
        Rig rig;   // a different bank format
        rig.bank.identity.format += 1;
        require(!rig.create() && rig.err.find("format") != std::string::npos, "a bank of another format: " + rig.err);
    }
    {
        Rig rig;   // a program libgxm would refuse
        rig.bank.corrupt_first_program = true;
        rig.bank.expect(later_frame(1));
        require(!rig.create(), "a bank with a program that fails sceGxmProgramCheck is refused");
        require(rig.err.find("sceGxmProgramCheck") != std::string::npos, "the message names the check: " + rig.err);
    }
    // In every case libgxm was never initialized: vitaGL may start normally (M17-D11), and no memory was allocated.
    require(shim_find("sceGxmInitialize") == SIZE_MAX, "no sceGxmInitialize call");
    require(shim_find("sceKernelAllocMemBlock") == SIZE_MAX, "no pool was allocated");
    require_clean();
}

GXM_TEST("a frame runs end to end: scenes paired, serials in order, the present last, no sceGxmFinish before teardown") {
    Rig rig;
    const FrameList frame = synthetic_frame(1);
    rig.bank.expect(frame);
    rig.create_ok();
    shim_set_auto_complete_on_wait(true);
    const size_t start = shim_calls().size();
    execute_ok(*rig.renderer, frame);
    require(rig.renderer->name() == std::string("gxm") && rig.renderer->supports_nv2a_vertices(), "name and GPU vertices");

    // Two passes and the present: three scenes, begun and ended in turn.
    std::vector<std::string> scene_calls;
    for (const GxmCall& call : std::vector<GxmCall>(shim_calls().begin() + long(start), shim_calls().end()))
        if (call.name == "sceGxmBeginScene" || call.name == "sceGxmEndScene") scene_calls.push_back(call.name);
    require((scene_calls == std::vector<std::string>{"sceGxmBeginScene", "sceGxmEndScene", "sceGxmBeginScene",
                                                     "sceGxmEndScene", "sceGxmBeginScene", "sceGxmEndScene"}),
            "three scenes, each begun and ended");
    require((end_scene_serials(start) == std::vector<uint32_t>{1, 2, 3}), "the scenes end with serials 1, 2, 3");
    // The present is the last scene: one queue entry follows it, and its draw is a six-index triangle list.
    const size_t last_end = [&] {
        size_t found = SIZE_MAX;
        for (size_t i = start; i < shim_calls().size(); ++i)
            if (shim_calls()[i].name == "sceGxmEndScene") found = i;
        return found;
    }();
    const size_t last_begin = [&] {
        size_t found = SIZE_MAX;
        for (size_t i = start; i < shim_calls().size(); ++i)
            if (shim_calls()[i].name == "sceGxmBeginScene") found = i;
        return found;
    }();
    require(shim_find("sceGxmDisplayQueueAddEntry", last_end) != SIZE_MAX, "the queue entry follows the present scene");
    const size_t present_draw = shim_find("sceGxmDraw", last_begin);
    require(present_draw < last_end && shim_calls()[present_draw].args[4] == 6, "the present draws its six indices");
    // Draws: 5 in the passes plus the 3 clears that are geometry (two colour clears, one depth clear) plus the present.
    require(count_named("sceGxmDraw", start) == 9, "nine draws");
    require(count_named("sceGxmSetFragmentTexture", start) >= 2, "the texture and the target were bound");
    // Nothing waits or finishes the GPU on the frame path.
    require(shim_count("sceGxmFinish") == 0, "no sceGxmFinish");
    require(shim_wait_calls() == 0, "no wait: nothing was in flight");
    require_clean();

    rig.renderer.reset();   // teardown: the only sceGxmFinish, then terminate
    const size_t finish = shim_find("sceGxmFinish");
    require(shim_count("sceGxmFinish") == 1 && finish > last_end, "sceGxmFinish once, at teardown");
    require(shim_find("sceGxmTerminate", finish) != SIZE_MAX, "then sceGxmTerminate");
    // The SDK's order (graphics guide 4.6, 11.3; spec M17-D2): the GPU is idle and the programs are unbound before the first
    // program is released, and the patcher goes after the last release. The shim also reports a release that breaks the rule.
    const size_t first_release = std::min(shim_find("sceGxmShaderPatcherReleaseVertexProgram", finish),
                                          shim_find("sceGxmShaderPatcherReleaseFragmentProgram", finish));
    require(first_release != SIZE_MAX, "the cache released its programs after the finish");
    require(shim_find("sceGxmShaderPatcherReleaseVertexProgram", start) >= finish &&
                shim_find("sceGxmShaderPatcherReleaseFragmentProgram", start) >= finish,
            "no program was released before sceGxmFinish");
    const size_t unbind_vertex = shim_find("sceGxmSetVertexProgram", finish);
    const size_t unbind_fragment = shim_find("sceGxmSetFragmentProgram", finish);
    require(unbind_vertex < first_release && unbind_fragment < first_release, "both programs were unbound before the first release");
    require(shim_calls()[unbind_vertex].args[1] == 0 && shim_calls()[unbind_fragment].args[1] == 0, "unbound means set to NULL");
    require(shim_find("sceGxmShaderPatcherUnregisterProgram", first_release) != SIZE_MAX, "then the programs were unregistered");
    require(shim_find("sceGxmShaderPatcherDestroy", first_release) != SIZE_MAX, "and the patcher destroyed");
    require_clean();
}

GXM_TEST("every scene draws with libgxm's 1e-5 W clamp on, on a colour target and on the back buffer, in both modes") {
    // Spec M17-D4 (amended 2026-10-18): libgxm divides by w (after the W clamp) before the MTE's back-face and
    // off-screen culls (GPU User's Guide, MTE; context.h, sceGxmSetViewport). With the clamp off, a vertex behind the
    // camera (w < 0, which the fixed-function programs and the NV2A tail both pass on) lands mirrored through the screen
    // centre, and near-camera triangles of the ground and walls were culled whole. The clamp is libgxm's default
    // (context.h: value 1e-5, enabled); the renderer enables it after every sceGxmBeginScene, in both modes, and never
    // changes its value or turns it off.
    for (const bool compat : {false, true}) {
        Rig rig;
        rig.options.gxm_gles2_compat = compat;
        const FrameList frame = synthetic_frame(1);   // a colour-target pass, a back-buffer pass, the present
        rig.bank.expect(frame, compat);
        rig.create_ok();
        shim_set_auto_complete_on_wait(true);
        const size_t start = shim_calls().size();
        execute_ok(*rig.renderer, frame);
        const std::string mode = compat ? "compat: " : "normal: ";
        // Each scene's draws, and the clamp calls made between its sceGxmBeginScene and its first draw.
        size_t scenes_with_draws = 0;
        const std::vector<GxmCall>& calls = shim_calls();
        for (size_t i = start; i < calls.size(); ++i) {
            if (calls[i].name != "sceGxmBeginScene") continue;
            const size_t end = shim_find("sceGxmEndScene", i);
            require(end != SIZE_MAX, mode + "every scene ends");
            const size_t first_draw = shim_find("sceGxmDraw", i);
            if (first_draw > end) continue;
            ++scenes_with_draws;
            const size_t present = shim_find("sceGxmDisplayQueueAddEntry", end);
            const bool is_present_scene = present != SIZE_MAX && shim_find("sceGxmBeginScene", end) > present;
            if (is_present_scene) continue;   // the present's quad has w = 1; the clamp the earlier scenes set stays
            const size_t enable = shim_find("sceGxmSetWClampEnable", i);
            require(enable < first_draw, mode + "the scene sets the W clamp before its first draw");
            require(calls[enable].args[1] == uint64_t(SCE_GXM_WCLAMP_MODE_ENABLED), mode + "the W clamp is enabled");
        }
        require(scenes_with_draws == 3, mode + "the target pass, the back-buffer pass and the present drew");
        for (size_t i = start; i < calls.size(); ++i)
            require(calls[i].name != "sceGxmSetWClampEnable" || calls[i].args[1] == uint64_t(SCE_GXM_WCLAMP_MODE_ENABLED),
                    mode + "the W clamp is never turned off");
        require(count_named("sceGxmSetWClampValue") == 0, mode + "the clamp value stays libgxm's default, 1e-5");
        require_clean();
    }
}

GXM_TEST("a frame's updates apply before its first draw, so draws around an update bind the same texels") {
    // Spec M17-D4: "A frame's texture creates and uploads run before its first draw", as the GLES2 backend orders them.
    // A draw recorded before an update therefore samples the update's texels. Copy on write (M17-D7) protects only
    // the scenes of EARLIER frames that the GPU may still read. The device fixtures expect this order.
    Rig rig;
    FrameList frame;
    frame.begin_frame(1);
    frame.create_texture(1, TextureDesc{TextureFormat::RGBA8, 4, 4, 1, TextureUsage::Sampled});
    const std::vector<uint8_t> first(4 * 4 * 4, 0x11), second(4 * 4 * 4, 0x22);
    frame.update_texture(1, 0, first.data(), first.size());
    frame.begin_pass(Target::Backbuffer, ClearOp{});
    Sampler point;
    point.min = point.mag = Filter::Point;
    const Sampler samplers[2] = {point, Sampler{}};   // two samplers, so the second draw binds again
    for (int i = 0; i < 2; ++i) {
        DrawCall draw = t30::fixed_draw(frame);
        draw.program.stages[0].color_op = draw.program.stages[0].alpha_op = StageOp::SelectArg1;
        draw.textures[0] = {1, samplers[i]};
        frame.draw(draw);
        if (i == 0) frame.update_texture(1, 0, second.data(), second.size());   // between the two draws
    }
    frame.end_pass();
    frame.present();
    rig.bank.expect(frame);
    rig.create_ok();
    shim_set_auto_complete_on_wait(true);
    const size_t start = shim_calls().size();
    execute_ok(*rig.renderer, frame);
    const std::vector<GxmCall> binds = t30::calls_named("sceGxmSetFragmentTexture", start);
    // The two draws, then the present's own bind of the back buffer.
    require(binds.size() == 3, "two draws and the present bind, not " + std::to_string(binds.size()));
    for (size_t draw = 0; draw < 2; ++draw) {
        const SceGxmTexture texture = blob_as<SceGxmTexture>(binds[draw], 2);
        const uint8_t* texels = static_cast<const uint8_t*>(sceGxmTextureGetData(&texture));
        require(texels[0] == 0x22 && texels[63] == 0x22, "the draw samples the update's texels, whichever side it is on");
    }
    require_clean();
}

GXM_TEST("the same frames make the same libgxm calls twice") {
    const auto run = [] {
        Rig rig;
        const FrameList first = synthetic_frame(1), second = later_frame(2);
        rig.bank.expect(first);
        rig.bank.expect(second);
        rig.create_ok();
        shim_set_auto_complete_on_wait(true);
        const size_t start = shim_calls().size();
        execute_ok(*rig.renderer, first);
        execute_ok(*rig.renderer, second);
        std::vector<std::string> names = call_names(start);
        rig.renderer.reset();
        require_clean();
        return names;
    };
    const std::vector<std::string> a = run(), b = run();
    require(a.size() > 100, "a real sequence");
    require(a == b, "the call sequence is the same on a second run");
}

GXM_TEST("frame slots retire by notification: a full ring waits once, on the newest submitted serial") {
    Rig rig;
    const FrameList warm = synthetic_frame(1);
    rig.bank.expect(warm);
    rig.bank.expect(later_frame(2));
    rig.create_ok();
    execute_ok(*rig.renderer, warm);   // creates the texture and target the later frames use
    // The first frame's three scenes are serials 1-3. Two more frames of two scenes each (4-7), one slot each, none finished
    // (the GPU is "busy").
    for (uint64_t number = 2; number <= 3; ++number) execute_ok(*rig.renderer, later_frame(number));
    require(shim_wait_calls() == 0, "three frames fit the three slots without a wait");
    require((end_scene_serials() == std::vector<uint32_t>{1, 2, 3, 4, 5, 6, 7}), "seven scenes so far");

    // The fourth frame needs slot 0 again, which the GPU has not released: one wait, naming serial 7 (the newest submitted;
    // an older serial could never be waited on, spec M17-D2).
    shim_set_auto_complete_on_wait(true);
    const size_t before = shim_calls().size();
    execute_ok(*rig.renderer, later_frame(4));
    require(shim_wait_calls() == 1, "exactly one wait");
    const size_t wait = shim_find("sceGxmNotificationWait", before);
    require(wait != SIZE_MAX, "the wait is recorded");
    const SceGxmNotification waited = notification_of(shim_calls()[wait], 0);
    require(waited.value == 7, "the wait names the newest submitted serial");
    require(shim_find("sceGxmDraw", before) > wait, "and it comes before the frame's first draw");

    // Everything has finished now: the next frames retire what the word reached and wait for nothing.
    const unsigned waits_before = shim_wait_calls();
    shim_complete_all();
    for (uint64_t number = 5; number <= 8; ++number) execute_ok(*rig.renderer, later_frame(number));
    require(shim_wait_calls() == waits_before || shim_wait_calls() == waits_before + 1,
            "at most the one wait for the ring catching up, never a wait per frame");
    require(shim_count("sceGxmFinish") == 0, "still no sceGxmFinish");
    require_clean();
}

GXM_TEST("a slot is released only when the notification word reaches the frame's LAST scene") {
    Rig rig;
    const FrameList warm = synthetic_frame(1);
    rig.bank.expect(warm);
    rig.bank.expect(later_frame(2));
    rig.create_ok();
    execute_ok(*rig.renderer, warm);                       // serials 1-3, slot 0
    execute_ok(*rig.renderer, later_frame(2));             // serials 4-5, slot 1
    execute_ok(*rig.renderer, later_frame(3));             // serials 6-7, slot 2
    shim_set_auto_complete_on_wait(true);
    // The GPU has finished through serial 4: the first scene of frame 2, not its present. Slot 0 (serial 3) is free.
    shim_complete_fragment(4);
    unsigned waits = shim_wait_calls();
    execute_ok(*rig.renderer, later_frame(4));             // slot 0: no wait
    require(shim_wait_calls() == waits, "frame 4 reuses slot 0 without waiting");
    // Slot 1 holds frame 2, whose last scene is serial 5: not done, so the next frame must wait for it.
    waits = shim_wait_calls();
    execute_ok(*rig.renderer, later_frame(5));
    require(shim_wait_calls() == waits + 1, "frame 5 waits: slot 1's frame still has a scene in flight");
    require_clean();
}

GXM_TEST("a draw on a texture that does not exist fails with a message, and leaves the scenes paired") {
    Rig rig;
    const FrameList warm = synthetic_frame(1);
    rig.bank.expect(warm);
    rig.create_ok();
    shim_set_auto_complete_on_wait(true);
    execute_ok(*rig.renderer, warm);
    FrameList frame;
    frame.begin_frame(2);
    ClearOp clear;
    clear.color = true;
    clear.depth = true;
    clear.stencil = true;
    frame.begin_pass(Target::Backbuffer, clear);
    DrawCall draw = t30::fixed_draw(frame);
    draw.program.stages[0].color_op = StageOp::SelectArg1;
    draw.textures[0].texture = 99;   // never created
    frame.draw(draw);
    frame.end_pass();
    frame.present();
    std::string err;
    require(!rig.renderer->execute(frame, err), "the frame is refused");
    require(!err.empty(), "and says why");
    require(count_named("sceGxmBeginScene") == count_named("sceGxmEndScene"), "scenes stayed paired");
    require_clean();
}

GXM_TEST("a probe copy is waited on before anything can draw into the back buffer again") {
    Rig rig;
    rig.options.probe_frames = {2};
    rig.options.probe_dir = "probes-go-here";
    const FrameList first = synthetic_frame(1), second = later_frame(2), third = later_frame(3);
    rig.bank.expect(first);
    rig.bank.expect(second);
    rig.bank.expect(third);
    rig.create_ok();
    shim_set_auto_complete_on_wait(true);
    probe_report_reset();
    execute_ok(*rig.renderer, first);
    require(shim_find("sceGxmTransferCopy") == SIZE_MAX, "frame 1 is not a probe frame");
    const size_t before = shim_calls().size();
    execute_ok(*rig.renderer, second);

    const size_t copy = shim_find("sceGxmTransferCopy", before);
    require(copy != SIZE_MAX, "the probe frame copies the back buffer");
    const GxmCall& copy_call = shim_calls()[copy];
    require(copy_call.args[0] == 640 && copy_call.args[1] == 480, "the whole 640x480 back buffer");
    const SceGxmNotification done = notification_of(copy_call, 19);
    require(done.address == sceGxmGetNotificationRegion() + 1, "the copy signals region entry 1, not the scenes' word");
    // The wait on that copy comes before the present scene, so before every later scene.
    size_t copy_wait = SIZE_MAX;
    for (size_t i = copy + 1; i < shim_calls().size(); ++i) {
        if (shim_calls()[i].name != "sceGxmNotificationWait") continue;
        const SceGxmNotification waited = notification_of(shim_calls()[i], 0);
        if (waited.address == done.address && waited.value == done.value) {
            copy_wait = i;
            break;
        }
    }
    require(copy_wait != SIZE_MAX, "the copy's notification is waited on");
    require(copy < copy_wait, "after it was submitted");
    const size_t next_scene = shim_find("sceGxmBeginScene", copy);
    require(next_scene != SIZE_MAX && copy_wait < next_scene, "and before the present scene that follows the passes");
    // The probe is reported with the host's directory, and the log line is the usual one.
    require(probe_report_calls().size() == 1, "one probe reported");
    require(probe_report_calls()[0].frame == 2 && probe_report_calls()[0].directory == "probes-go-here", "frame and folder");
    require(probe_report_calls()[0].width == 640 && probe_report_calls()[0].rgba.size() == 640u * 480u * 4u, "the image");
    require(!rig.log_with("probe frame 2:").empty(), "the probe line is logged");

    // The next frame draws into the back buffer after the copy finished; frame 3 is not probed.
    execute_ok(*rig.renderer, third);
    require(count_named("sceGxmTransferCopy") == 1, "a listed frame is probed once");
    require_clean();
}

GXM_TEST("a fragment miss draws magenta and is written to the miss file; a repeat adds no line") {
    Rig rig;
    const FrameList warm = synthetic_frame(1);
    rig.bank.expect(warm);
    rig.create_ok();
    shim_set_auto_complete_on_wait(true);
    execute_ok(*rig.renderer, warm);
    execute_ok(*rig.renderer, fragment_miss_frame(2));
    execute_ok(*rig.renderer, fragment_miss_frame(3));
    const std::vector<std::string> lines = rig.miss_lines();
    require(lines.size() == 1 && starts_with(lines[0], "fragment "), "one fragment key in the miss file");
    rig.renderer->report_statistics();
    require(!rig.log_with("GXM bank: misses 2 (strict fallback 0, magenta 2)").empty(), "both draws counted as magenta");
    require_clean();
}

GXM_TEST("--gxm-strict-bank and a deterministic run fail on the first miss, with the key in the miss file") {
    for (int mode = 0; mode < 2; ++mode) {
        Rig rig;
        rig.options.gxm_strict_bank = mode == 0;
        rig.options.gxm_deterministic = mode == 1;
        const FrameList warm = synthetic_frame(1);
        rig.bank.expect(warm);
        rig.create_ok();
        shim_set_auto_complete_on_wait(true);
        execute_ok(*rig.renderer, warm);
        std::string err;
        require(!rig.renderer->execute(fragment_miss_frame(2), err), "the miss ends the run");
        require(err.find("missed the fragment program") != std::string::npos, "the message names the miss: " + err);
        const std::vector<std::string> lines = rig.miss_lines();
        require(lines.size() == 1 && starts_with(lines[0], "fragment "), "the key is written before the run ends");
        // The failed frame's scenes were still ended, so the shim saw no unpaired BeginScene.
        require(count_named("sceGxmBeginScene") == count_named("sceGxmEndScene"), "scenes stayed paired");
        require_clean();
    }
}

GXM_TEST("the patched-program budgets come from GpuOptions, and a full cache fails execute naming the budget") {
    // The synthetic frame patches a fixed and an NV2A vertex program and a stage and a combiner fragment program, so a
    // budget of one of either kind is exceeded by its second program (M17-D10 "Patched objects": never evicted).
    for (int kind = 0; kind < 2; ++kind) {
        Rig rig;
        if (kind == 0) rig.options.gxm_patched_vertex_programs = 1;
        else rig.options.gxm_patched_fragment_programs = 1;
        const FrameList frame = synthetic_frame(1);
        rig.bank.expect(frame);
        rig.create_ok();
        shim_set_auto_complete_on_wait(true);
        std::string err;
        require(!rig.renderer->execute(frame, err), "the second program does not fit a budget of one");
        const std::string cache = kind == 0 ? "patched vertex program cache is full (1 programs)"
                                            : "patched fragment program cache is full (1 programs)";
        require(err.find(cache) != std::string::npos, "the message names the cache and its budget: " + err);
        require(count_named("sceGxmBeginScene") == count_named("sceGxmEndScene"), "scenes stayed paired");
    }
    // The defaults are the game's census budgets, and they hold the frame.
    Rig rig;
    require(rig.options.gxm_patched_vertex_programs == 96 && rig.options.gxm_patched_fragment_programs == 64,
            "the defaults are the census budgets");
    const FrameList frame = synthetic_frame(1);
    rig.bank.expect(frame);
    rig.create_ok();
    shim_set_auto_complete_on_wait(true);
    execute_ok(*rig.renderer, frame);
    require_clean();
}

GXM_TEST("a missing vertex program fails execute even without --gxm-strict-bank") {
    Rig rig;
    const FrameList warm = synthetic_frame(1);
    rig.bank.expect(warm);
    rig.create_ok();
    shim_set_auto_complete_on_wait(true);
    execute_ok(*rig.renderer, warm);
    std::string err;
    require(!rig.renderer->execute(vertex_miss_frame(2), err), "no vertex program, no CPU route, no omitted draw");
    require(err.find("no vertex program") != std::string::npos, "the message says so: " + err);
    const std::vector<std::string> lines = rig.miss_lines();
    require(!lines.empty() && starts_with(lines[0], "vertex "), "the vertex key is in the miss file");
    require_clean();
}

GXM_TEST("report_statistics writes the lines of M17-D22 once, and every 600th frame") {
    Rig rig;
    const FrameList first = synthetic_frame(1), at_600 = later_frame(600);
    rig.bank.expect(first);
    rig.bank.expect(at_600);
    rig.create_ok();
    shim_set_auto_complete_on_wait(true);
    execute_ok(*rig.renderer, first);
    require(rig.log_with("GXM bank:").empty(), "no statistics before frame 600");
    execute_ok(*rig.renderer, at_600);
    const auto lines_with = [&](const char* prefix) { return rig.log_with(prefix); };
    require(lines_with("GXM bank: misses 0 (strict fallback 0, magenta 0)").size() == 1, "the bank line, at frame 600");
    require(lines_with("GXM slots: overflows 0, split draws 0, peak bytes ").size() == 1, "the slots line");
    require(lines_with("GXM targets: scenes-per-frame overflows 0").size() == 1, "the targets line");
    require(lines_with("GXM patcher: failures 0, vertex programs ").size() == 1, "the patcher line");
    require(lines_with("GXM uniforms: reused ").size() == 1, "the uniforms line");
    require(lines_with("GXM opaque alpha: ").size() == 1, "the opaque-alpha line");
    require(lines_with("GXM fragment-free draws: ").size() == 1, "the fragment-free line");
    require(lines_with("GXM culled draws: ").size() == 1, "the culled line");
    require(lines_with("GXM frame arenas: runs drawn in place 0, runs copied ").size() == 1, "the frame arenas line");
    require(!lines_with("GXM time execute: ").empty(), "and the time scopes");

    // At exit the same lines again, once, whatever the number of calls.
    rig.renderer->report_statistics();
    rig.renderer->report_statistics();
    require(lines_with("GXM bank: misses 0").size() == 2, "frame 600 and exit");
    // The patcher's pools are reported at boot and at exit.
    require(!lines_with("gxm patcher (boot):").empty() && !lines_with("gxm patcher (exit):").empty(), "patcher usage lines");
    // The device's memory lines took the place of vitaGL's free-RAM line.
    require(!lines_with("gxm memory: free user ").empty(), "the budget lines are logged");
    require_clean();
}

GXM_TEST("read_color_image copies the back buffer or a target through the probe buffer, and refuses without one") {
    {
        Rig rig;
        const FrameList frame = synthetic_frame(1);
        rig.bank.expect(frame);
        rig.create_ok();
        shim_set_auto_complete_on_wait(true);
        execute_ok(*rig.renderer, frame);
        ColorImage image;
        std::string err;
        require(!rig.renderer->read_color_image(0, image, err) && err.find("probe buffer") != std::string::npos,
                "no probe buffer, no read-back: " + err);
    }
    Rig rig;
    rig.options.probe_frames = {1000000};   // a frame that is never reached: the probe buffer exists, nothing is probed
    const FrameList frame = synthetic_frame(1);
    rig.bank.expect(frame);
    rig.create_ok();
    shim_set_auto_complete_on_wait(true);
    execute_ok(*rig.renderer, frame);
    ColorImage image;
    std::string err;
    require(rig.renderer->read_color_image(0, image, err), "back buffer: " + err);
    require(image.width == 640 && image.height == 480 && image.rgba.size() == 640u * 480u * 4u, "640x480 RGBA");
    require(rig.renderer->read_color_image(10, image, err), "target: " + err);
    require(image.width == 640 && image.height == 480, "the target is 640x480");
    require(!rig.renderer->read_color_image(77, image, err) && err.find("not a live colour target") != std::string::npos,
            "an unknown target: " + err);
    // Reading changes nothing a later frame needs: a frame after it still runs, and nothing finished the GPU.
    execute_ok(*rig.renderer, later_frame(2));
    require(shim_count("sceGxmFinish") == 0, "no sceGxmFinish");
    require_clean();
}

GXM_TEST("textures and targets are destroyed by a frame of their own, and a destroyed id cannot come back") {
    Rig rig;
    const FrameList first = synthetic_frame(1);
    rig.bank.expect(first);
    rig.create_ok();
    shim_set_auto_complete_on_wait(true);
    execute_ok(*rig.renderer, first);
    FrameList destroy;
    destroy.begin_frame(2);
    destroy.destroy_texture(10);
    destroy.destroy_texture(1);
    destroy.present();
    std::string err;
    const bool destroyed = rig.renderer->execute(destroy, err);
    require(destroyed, "a frame of destroys alone: " + err);
    // The same ids may not come back (ids are never reused): the frame validation says so.
    FrameList again;
    again.begin_frame(3);
    again.create_texture(10, TextureDesc{TextureFormat::RGBA8, 640, 480, 1, TextureUsage::ColorTarget});
    again.present();
    require(!rig.renderer->execute(again, err), "a destroyed id cannot be created again");
    require_clean();
}

// ---- the arena fence (spec M17-D5a item 4; plan Task 39) ---------------------------------------------------------------

namespace {
// The index of the last recorded call named `name`, or SIZE_MAX.
size_t last_named(const char* name) {
    size_t found = SIZE_MAX;
    const std::vector<GxmCall>& calls = shim_calls();
    for (size_t i = 0; i < calls.size(); ++i)
        if (calls[i].name == name) found = i;
    return found;
}
}  // namespace

GXM_TEST("the arena fence is the vertex word's: never the fragment word's, and a wait names the newest submitted serial") {
    Rig rig;
    const FrameList frame = synthetic_frame(1);   // a heap arena: nothing of it is read after execute()
    rig.bank.expect(frame);
    rig.create_ok();
    shim_set_auto_complete_on_wait(true);
    execute_ok(*rig.renderer, frame);
    require(rig.renderer->arena_fence() == 0, "a frame that drew nothing in place is recycled at once");

    // Every scene ended with both notifications; the present, the last, with serial 3.
    const GxmCall& present_end = shim_calls()[last_named("sceGxmEndScene")];
    const SceGxmNotification vertex = blob_as<SceGxmNotification>(present_end, 1);
    const SceGxmNotification fragment = blob_as<SceGxmNotification>(present_end, 2);
    require(vertex.value == 3 && fragment.value == 3 && vertex.address != fragment.address,
            "the present's two notifications: serial 3 on two words");
    require(vertex.address == fragment.address + 2, "the vertex word is entry 2 after the scenes' word");

    require(!rig.renderer->arena_fence_passed(3), "pending while the vertex work is");
    require(shim_complete_fragment(3) == 3 && !rig.renderer->arena_fence_passed(3),
            "the fragment word reaching 3 does not pass the fence");
    require(shim_complete_vertex(1) == 1 && rig.renderer->arena_fence_passed(1) && !rig.renderer->arena_fence_passed(2),
            "the vertex word decides, serial by serial");

    // A wait names the newest submitted serial, on the vertex word, whatever older fence it was given (M17-D2).
    const unsigned waits = shim_wait_calls();
    rig.renderer->wait_arena_fence(2);
    require(shim_wait_calls() == waits + 1, "one wait");
    const SceGxmNotification named = blob_as<SceGxmNotification>(shim_calls()[last_named("sceGxmNotificationWait")], 0);
    require(named.address == vertex.address && named.value == 3, "the newest submitted serial on the vertex word");
    require(rig.renderer->arena_fence_passed(3), "every fence has passed after it");
    rig.renderer->wait_arena_fence(3);
    require(shim_wait_calls() == waits + 1, "a fence that passed needs no wait");
    require_clean();
}

GXM_TEST("a frame recorded into a mapped frame arena draws no run from a slot, and its arena fence is its present serial") {
    // Spec M17-D5a: the host's blocks reach the renderer through GpuOptions::frame_arenas, create_device maps them, and
    // the draws read the runs in place. The GPU reads them until the vertex notification of the frame's last scene.
    Rig rig;
    for (int i = 0; i < 3; ++i) {
        const SceUID uid = sceKernelAllocMemBlock("frame arena", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, 1u << 20, nullptr);
        void* base = nullptr;
        require(uid >= 0 && sceKernelGetMemBlockBase(uid, &base) == SCE_OK, "the host's block");
        rig.options.frame_arenas.push_back(ArenaBlock{static_cast<uint8_t*>(base), (1u << 20) - 4096, 4096});
    }
    const FrameList frame = synthetic_frame(1, &rig.options.frame_arenas[1]);
    require(frame.arena().data() == rig.options.frame_arenas[1].data, "the frame is on the second block");
    rig.bank.expect(frame);
    rig.create_ok();
    require(rig.log_with("gxm memory: frame-arena-").size() == 3, "the three arenas' memory lines");
    shim_set_auto_complete_on_wait(true);
    const size_t start = shim_calls().size();
    execute_ok(*rig.renderer, frame);

    // Every draw of the two passes read its vertices from the block (the present reads its own quad).
    const uint8_t* block = frame.arena().data();
    const size_t present_begin = [&] {
        size_t found = SIZE_MAX;
        for (size_t i = start; i < shim_calls().size(); ++i)
            if (shim_calls()[i].name == "sceGxmBeginScene") found = i;
        return found;
    }();
    size_t in_block = 0;
    for (size_t i = start; i < present_begin; ++i) {
        const GxmCall& call = shim_calls()[i];
        if (call.name != "sceGxmSetVertexStream" || call.args[1] != 0) continue;
        const uintptr_t stream = uintptr_t(call.args[2]);
        const uintptr_t base = reinterpret_cast<uintptr_t>(block);
        const bool clear_geometry = stream < base || stream >= base + frame.arena().size();
        in_block += clear_geometry ? 0 : 1;
    }
    require(in_block == 5, "each of the five draws' streams points into the block");
    require(rig.renderer->arena_fence() == 3, "the fence is the present's serial");
    require(!rig.renderer->arena_fence_passed(3), "pending until the vertex word reaches it");
    require(shim_complete_vertex(3) == 3 && rig.renderer->arena_fence_passed(3), "then passed");
    rig.renderer->report_statistics();
    require(rig.log_with("GXM frame arenas: runs drawn in place ").size() == 1 &&
                rig.log_with("GXM frame arenas: runs drawn in place 0").empty() &&
                rig.log_with("GXM frame arenas: runs drawn in place ")[0].find(", runs copied 0") != std::string::npos,
            "every run in place, none copied");
    require_clean();
}
