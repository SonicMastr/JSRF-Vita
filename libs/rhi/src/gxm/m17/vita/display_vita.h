#pragma once
// M17 display queue and present (spec M17-D13; plan Task 27). Vita only. device_vita creates the display buffers, their
// sync objects and the 960x544 render target; this file owns what happens to them each frame.
//
// Three CDRAM display buffers (960x544 A8B8G8R8, pitch 960), zeroed once at allocation, one sync object each. The
// present scene draws the 640x480 back buffer, bilinearly filtered, into the centred 725x544 rectangle and writes
// nothing outside it, so the bars stay black without a CPU framebuffer copy (present_plan.h).
//
// The display-queue callback runs on libgxm's display thread. It calls only sceDisplaySetFrameBuf(...,
// SCE_DISPLAY_SETBUF_NEXTFRAME) and sceDisplayWaitSetFrameBuf: any libgxm call there fails with
// SCE_GXM_ERROR_INVALID_THREAD (SDK gxm/display_queue.h, spec M17-D13).
#include <psp2/gxm.h>

#include <atomic>
#include <string>

#include "gxm/m17/statistics.h"
#include "gxm/m17/vita/device.h"

namespace rhi::gxm::m17::vita {

// The GPU-limit signal's frame ends (spec M18-D1, gxm/m17/gpu_limit.h): each display callback's record, from libgxm's
// display thread to the render thread, through a single-producer, single-consumer ring of plain records. A full ring
// drops the record and counts it; the render thread drains it at every execute().
class FragmentLog {
public:
    struct Record {
        uint64_t frame = 0;             // the renderer's count of executed frames, this one's
        uint64_t submit_ns = 0;         // after the present scene's sceGxmEndScene (steady_clock)
        uint64_t callback_ns = 0;       // when the callback began
        uint64_t previous_end_ns = 0;   // when the previous callback returned; 0 before the first
    };
    // The display thread only.
    void push(const Record& record);
    uint64_t previous_end_ns = 0;   // the display thread's own: when its last callback returned
    // The render thread only.
    bool pop(Record& record);
    uint64_t dropped() const { return dropped_.load(std::memory_order_relaxed); }

private:
    static constexpr uint32_t kSlots = 64;   // a few seconds of frames: the render thread drains every frame
    Record records_[kSlots];
    std::atomic<uint32_t> head_{0};   // written by push (release), read by pop (acquire)
    std::atomic<uint32_t> tail_{0};   // written by pop (release), read by push (acquire)
    std::atomic<uint64_t> dropped_{0};
};

// What sceGxmDisplayQueueAddEntry copies for the callback (sceGxmInitialize's displayQueueCallbackDataSize). The
// product displayQueueMaxPendingCount x size must stay within 512 bytes (SDK guide 3.1): 4 x 40 on a 64-bit shim.
struct DisplayEntry {
    void* base;                  // the display buffer to show
    std::atomic<int>* error;     // where the callback leaves a failure, for the next present to report
    FragmentLog* fragments;      // where the callback records its frame's end (M18-D1); null: nowhere
    uint64_t frame;              // FragmentLog::Record::frame
    uint64_t submit_ns;          // FragmentLog::Record::submit_ns
};
constexpr uint32_t kDisplayEntryBytes = sizeof(DisplayEntry);
static_assert(4 * sizeof(DisplayEntry) <= 512, "SDK: displayQueueMaxPendingCount x callbackDataSize <= 512");

// sceGxmInitializeParams::displayQueueCallback.
void display_queue_callback(const void* entry);

// The two programs the present draws with, patched by Task 30's program cache from the bank's PresentVertex and
// PresentFragment. This file registers no program (the cache owns the patcher's programs).
struct PresentPrograms {
    const SceGxmVertexProgram* vertex = nullptr;
    const SceGxmFragmentProgram* fragment = nullptr;
};

// Takes over scan-out: builds the bilinear, clamped texture over the 640x480 back buffer, shows the zeroed display
// buffer 0 and waits for the flip. Call once after create_device and before the first present(). Teardown
// (destroy_device) stops scan-out again.
bool start_display(Device& device, std::string& err);

// Draws and queues one frame's present: a scene on the 960x544 target into the next display buffer (begin scene with
// that buffer's sync object as the fragment sync, the quad, an end scene that signals the fragment notification
// {serials.word, serials.next}, then serials.submitted = serials.next++ as every scene does), then sceGxmPadHeartbeat
// under Razor, then sceGxmDisplayQueueAddEntry(front sync, back sync). It is the frame's last scene; it counts itself on
// the 960x544 size (count_scene, target_sizes.h) and resets nothing: the frame start resets the counts
// (reset_scene_counts). The caller invalidates the shadow with present_touched_fields() afterwards. With `fragments`,
// the entry also carries `frame` and the present scene's submission time, and the callback records the frame's end
// there (spec M18-D1).
bool present(Device& device, const PresentPrograms& programs, BackendStats& stats, std::string& err,
             FragmentLog* fragments = nullptr, uint64_t frame = 0);

}  // namespace rhi::gxm::m17::vita
