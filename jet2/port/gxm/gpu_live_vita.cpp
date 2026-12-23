#include "gpu_live_vita.h"

#include <malloc.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/razor_hud.h>
#include <psp2/sysmodule.h>

#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>

#include "errors.h"
#include "gpu_live.h"
#include "host.h"

namespace jet2::gxm {
namespace {

// gpu_live.h's entries are the module's: the reading copies them out of its buffer by these layouts.
static_assert(sizeof(LiveEntryHeader) == sizeof(SceRazorGpuLiveEntryHeader));
static_assert(sizeof(LiveJob) == sizeof(SceRazorGpuLiveEntryJob));
static_assert(offsetof(LiveJob, type) == offsetof(SceRazorGpuLiveEntryJob, type));
static_assert(offsetof(LiveJob, scene) == offsetof(SceRazorGpuLiveEntryJob, scene_index));
static_assert(offsetof(LiveJob, values) == offsetof(SceRazorGpuLiveEntryJob, job_values));
static_assert(offsetof(LiveJob, process) == offsetof(SceRazorGpuLiveEntryJob, process_id));
static_assert(sizeof(LiveParameterBuffer) == sizeof(SceRazorGpuLiveEntryParameterBuffer));
static_assert(offsetof(LiveParameterBuffer, peak_bytes) == offsetof(SceRazorGpuLiveEntryParameterBuffer, peak_usage_value));
static_assert(sizeof(LiveFrame) == sizeof(SceRazorGpuLiveEntryFrame));
static_assert(offsetof(LiveFrame, active_us) == offsetof(SceRazorGpuLiveEntryFrame, gpu_activity_duration_time));
static_assert(kLiveEntryFrame == SCE_RAZOR_LIVE_TRACE_METRIC_ENTRY_TYPE_FRAME);
static_assert(static_cast<int>(LiveJobType::kFragment0) == SCE_RAZOR_LIVE_TRACE_METRIC_JOB_TYPE_FRAGMENT0);

// A frame with one scene is about ten entries of at most 0x48 bytes; this holds several hundred.
constexpr uint32_t kBufferBytes = 64 * 1024;
constexpr uint32_t kReportFrames = 60;
// After a change of group: the answers that may still hold jobs of the group before are not counted.
constexpr uint32_t kSettleFrames = 2;

enum class State { kOff, kLoaded, kRunning, kFailed };

struct Live {
    State state = State::kOff;
    bool rotate = false;
    uint32_t group = SCE_RAZOR_GPU_LIVE_METRICS_GROUP_OVERVIEW_1;
    uint32_t process = 0;
    // Double-buffered (guide 2.7): the module fills one while the other, handed back by the same call, is read.
    uint8_t* buffers[2] = {nullptr, nullptr};
    uint32_t next = 0;
    uint32_t frames = 0;   // since the last report
    uint32_t settle = 0;
    std::unique_ptr<LiveTotals> totals;
};

Live g_live;   // the render thread's, but for load_gpu_live before that thread exists

bool start_group(uint32_t group) {
    if (!note_result("sceRazorGpuLiveSetMetricsGroup", sceRazorGpuLiveSetMetricsGroup(group))) return false;
    if (!note_result("sceRazorGpuLiveStart", sceRazorGpuLiveStart())) return false;
    g_live.group = group;
    g_live.totals = std::make_unique<LiveTotals>(g_live.process, group);
    g_live.settle = kSettleFrames;
    return true;
}

void start() {
    g_live.state = State::kFailed;
    for (uint8_t*& buffer : g_live.buffers) {
        buffer = static_cast<uint8_t*>(memalign(64, kBufferBytes));
        if (buffer == nullptr) {
            HostLog("gxm live: no memory for the result buffers");
            return;
        }
    }
    g_live.process = static_cast<uint32_t>(sceKernelGetProcessId());
    if (!start_group(g_live.group)) return;
    g_live.state = State::kRunning;
    HostLog("gxm live: metrics group %u%s, process 0x%x, a report every %u frames", g_live.group,
            g_live.rotate ? " first (rotating)" : "", g_live.process, kReportFrames);
}

// The next group of the four, for the next report. A failure ends the metrics: they may be stopped by then.
void rotate_group() {
    if (note_result("sceRazorGpuLiveStop", sceRazorGpuLiveStop()) &&
        start_group((g_live.group + 1) % SCE_RAZOR_GPU_LIVE_METRICS_GROUP_NUM))
        return;
    g_live.state = State::kFailed;
    HostLog("gxm live: the group could not be changed; no more metrics");
}

}  // namespace

void load_gpu_live() {
    const char* wanted = std::getenv("JET2_GPU_LIVE");
    if (wanted == nullptr || *wanted == 0) return;
    if (std::strcmp(wanted, "rotate") == 0) {
        g_live.rotate = true;
    } else {
        const unsigned long group = std::strtoul(wanted, nullptr, 10);
        if (group >= SCE_RAZOR_GPU_LIVE_METRICS_GROUP_NUM) {
            HostLog("gxm live: JET2_GPU_LIVE is 0..3 or rotate, not %s", wanted);
            return;
        }
        g_live.group = static_cast<uint32_t>(group);
    }
    if (!note_result("sceSysmoduleLoadModule(RAZOR_HUD)", sceSysmoduleLoadModule(SCE_SYSMODULE_RAZOR_HUD))) return;
    g_live.state = State::kLoaded;
}

void gpu_live_presented(uint32_t) {
    if (g_live.state == State::kLoaded) start();   // here: libgxm is initialised, and every call is this thread's
    if (g_live.state != State::kRunning) return;
    SceRazorGpuLiveResultInfo results = {};
    const int result = sceRazorGpuLiveSetBuffer(g_live.buffers[g_live.next], kBufferBytes, &results);
    g_live.next ^= 1;
    if (!note_result("sceRazorGpuLiveSetBuffer", result)) {
        // not started (no LIVE = 1 in a hud_settings.ini), or the performance mode was taken away (guide 2.7)
        g_live.state = State::kFailed;
        HostLog("gxm live: sceRazorGpuLiveSetBuffer failed (0x%08x); no more metrics", static_cast<unsigned>(result));
        return;
    }
    if (g_live.settle != 0) {
        g_live.settle--;
    } else if (results.result_data != nullptr) {
        g_live.totals->add(static_cast<const uint8_t*>(results.result_data), results.entry_count,
                           results.buffer_size, results.overflow_count);
    }
    if (++g_live.frames < kReportFrames) return;
    g_live.frames = 0;
    for (const std::string& line : g_live.totals->lines()) HostLog("%s", line.c_str());
    if (g_live.rotate) rotate_group();
}

}  // namespace jet2::gxm
