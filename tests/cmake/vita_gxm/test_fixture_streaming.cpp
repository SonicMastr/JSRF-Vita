// Shim tests of the GXM device fixtures' two streaming frames (apps/gxm_smoke/streaming_frames.h, fixture_suite.cpp) on the
// whole gxm renderer, with the Vita host's three 8 MiB frame arenas mapped (spec M17-D5, D5a).
//
// Since M17-D5a the frame slots are 2 MiB and hold a frame's uniform blocks and the runs of a frame that outgrew its arena;
// the vertex and index runs of the game's frames are drawn in place from the arenas. The fixtures' heavy frame, 5,898,240
// bytes of runs, stopped the device fixtures when its runs were copied into the slots ("a frame needs ... bytes, more than
// two slots hold"); recorded into an arena as the fixtures now record every frame (apps/gxm_smoke/frame_arenas.h), it is
// drawn in place, and the frame slots get a stream of their own that crosses from one slot into the next.
#include <algorithm>
#include <string>
#include <vector>

#include "frame_arenas.h"
#include "m17_fixture.h"
#include "probe_report_stand_in.h"
#include "renderer_fixture.h"
#include "streaming_frames.h"

using namespace rhi;
using namespace m17test;
using namespace t31;

namespace {

constexpr uint32_t kBlockBytes = 8u << 20;   // vita::kRecordingArenaMib, the guard included (host_native/vita/budget.h)
constexpr uint32_t kGuardBytes = 4096;       // host::kFrameArenaGuardBytes

// The Vita host's frame arenas (host_native/vita/frame_arenas.cpp): three uncached memblocks, the last page of each the
// overfetch guard, listed for the renderer to map.
void add_frame_arenas(Rig& rig) {
    for (int i = 0; i < 3; ++i) {
        const SceUID uid = sceKernelAllocMemBlock("frame arena", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, kBlockBytes, nullptr);
        void* base = nullptr;
        require(uid >= 0 && sceKernelGetMemBlockBase(uid, &base) == SCE_OK, "the host's block");
        rig.options.frame_arenas.push_back(ArenaBlock{static_cast<uint8_t*>(base), kBlockBytes - kGuardBytes, kGuardBytes});
    }
}

void execute_ok(Backend& renderer, const FrameList& frame) {
    std::string err;
    const bool ok = renderer.execute(frame, err);
    require(ok, "frame " + std::to_string(frame.frame_number()) + " failed: " + err);
}

// The single statistics line that starts with `prefix`, after report_statistics().
std::string statistic(Rig& rig, const std::string& prefix) {
    const std::vector<std::string> lines = rig.log_with(prefix);
    require(lines.size() == 1, "one '" + prefix + "' line, got " + std::to_string(lines.size()));
    return lines[0];
}

}  // namespace

GXM_TEST("the fixtures' heavy stream runs from a frame arena: every run drawn in place, none copied into the slots") {
    Rig rig;
    add_frame_arenas(rig);
    const FrameList frame = gxm_smoke::streaming_frame(122, gxm_smoke::kArenaStreamingDraws);
    require(frame.arena().size() == size_t(gxm_smoke::kArenaStreamingDraws) * gxm_smoke::kStreamingDrawBytes,
            "5,898,240 bytes of runs");
    rig.bank.expect(frame);
    rig.create_ok();
    shim_set_auto_complete_on_wait(true);
    gxm_smoke::ArenaRecordings recordings(rig.options.frame_arenas);
    std::string err;
    const bool ok = recordings.execute(*rig.renderer, frame, err);
    require(ok, "the stream failed: " + err);
    require(recordings.fence_waits() == 1, "the recording waited for its arena fence once");
    rig.renderer->report_statistics();
    require(statistic(rig, "GXM frame arenas: ") ==
                "GXM frame arenas: runs drawn in place " + std::to_string(gxm_smoke::kArenaStreamingDraws) +
                    ", runs copied 0, resident runs 0",   // spec M18-D4.11 added the resident count
            "every run in place: " + statistic(rig, "GXM frame arenas: "));
    require(statistic(rig, "GXM slots: ").rfind("GXM slots: overflows 0,", 0) == 0, "the slots held only uniforms");
    require_clean();
}

GXM_TEST("the fixtures' frame-slot stream runs from the heap: its runs are copied and cross into a second slot") {
    Rig rig;
    add_frame_arenas(rig);   // mapped, but this frame is not in them, as a game frame that outgrew its arena
    const FrameList frame = gxm_smoke::streaming_frame(123, gxm_smoke::kSlotStreamingDraws);
    rig.bank.expect(frame);
    rig.create_ok();
    shim_set_auto_complete_on_wait(true);
    execute_ok(*rig.renderer, frame);
    require(rig.renderer->arena_fence() == 0, "nothing of a heap frame is read after execute()");
    rig.renderer->report_statistics();
    require(statistic(rig, "GXM frame arenas: ") ==
                "GXM frame arenas: runs drawn in place 0, runs copied " + std::to_string(gxm_smoke::kSlotStreamingDraws) +
                    ", resident runs 0",
            "every run copied: " + statistic(rig, "GXM frame arenas: "));
    require(statistic(rig, "GXM slots: ").rfind("GXM slots: overflows 1,", 0) == 0,
            "the frame continued into a second slot: " + statistic(rig, "GXM slots: "));
    require_clean();
}

GXM_TEST("the heavy stream from the heap does not fit two frame slots, and the renderer names its bytes") {
    // What stopped the device fixtures before they recorded into frame arenas.
    Rig rig;
    const FrameList frame = gxm_smoke::streaming_frame(122, gxm_smoke::kArenaStreamingDraws);
    rig.bank.expect(frame);
    rig.create_ok();
    shim_set_auto_complete_on_wait(true);
    std::string err;
    require(!rig.renderer->execute(frame, err), "the renderer refuses the frame");
    require(err.find("GXM frame slots: a frame needs ") == 0 && err.find("more than two slots hold") != std::string::npos,
            "the slot message: " + err);
}
