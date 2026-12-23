// Razor's GPU live metrics, summed into a few log lines (SDK reference, Tools guide 2.7): what the GPU's own counters
// say each scene's vertex and fragment jobs cost and why. libSceRazorHud hands over a stream of entries once a frame
// (gpu_live_vita.h); this is the reading of that stream, which needs nothing of the Vita.
//
// One of four metrics groups is counted at a time, and a job's type says which group its values are of:
//   0  the parameter buffer: its peak, partial renders, vertex jobs paused for lack of room
//   1  USSE: the share of a job's time the shader cores were busy, and the fragment job's texture reads
//   2  counts: primitives and vertices into the vertex job and out of the tiling, pixels before and after hidden
//      surface removal
//   3  memory: bytes the tiling wrote to the parameter buffer, bytes the ISP read back
// Every time is in microseconds of the GPU's own clock, which is not the process clock (guide 2.7).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace jet2::gxm {

// The entries, laid out as VitaSDK's <psp2/razor_hud.h> has them (gpu_live_vita.cpp asserts the sizes are its).
constexpr uint16_t kLiveEntryJob = 0;               // SCE_RAZOR_LIVE_TRACE_METRIC_ENTRY_TYPE_JOB
constexpr uint16_t kLiveEntryParameterBuffer = 1;   // ..._TYPE_PARAMETER_BUFFER
constexpr uint16_t kLiveEntryFrame = 2;             // ..._TYPE_FRAME

struct LiveEntryHeader {
    uint16_t bytes;   // the whole entry's
    uint16_t type;    // kLiveEntry...
    int32_t reserved;
};
static_assert(sizeof(LiveEntryHeader) == 8);

// SceRazorLiveTraceMetricJobType: the group is in the type.
enum class LiveJobType : uint8_t {
    kFirmware, kVertex1, kFragment1, kVertex2, kFragment2, kVertex3, kFragment3, kVertex0, kFragment0
};

struct LiveJob {
    LiveEntryHeader header;
    uint64_t start_us;
    uint64_t end_us;
    uint8_t type;      // LiveJobType
    int8_t core;       // the GPU core it ran on
    uint16_t scene;    // the scene's index in its frame
    uint32_t frame;
    union {
        float shares[8];      // group 1: per cent of the job's time
        uint32_t counts[8];   // groups 2 and 3
    } values;
    uint32_t process;
    // The guide lists a partial-render flag as the job's last member; VitaSDK's header names this word `unk`.
    int32_t partial;
};
static_assert(sizeof(LiveJob) == 0x48);

struct LiveParameterBuffer {
    LiveEntryHeader header;
    uint64_t peak_us;
    uint32_t peak_bytes;
    uint8_t partial_render;
    uint8_t vertex_paused;
    uint16_t reserved;
};
static_assert(sizeof(LiveParameterBuffer) == 0x18);

struct LiveFrame {
    LiveEntryHeader header;
    uint64_t start_us;
    uint32_t duration_us;
    uint32_t frame;
    uint32_t active_us;   // the union of the frame's jobs
    int32_t reserved;
};
static_assert(sizeof(LiveFrame) == 0x20);

class LiveTotals {
public:
    static constexpr uint32_t kPlaces = 8;   // scenes of a frame told apart; later ones share the last

    // `own_process`: jobs of any other process are counted and left out. `group`: the metrics group being counted.
    LiveTotals(uint32_t own_process, uint32_t group);

    // One answer of sceRazorGpuLiveSetBuffer: `entries` entries within `bytes` bytes at `data`, and `lost`, the
    // entries its buffer had no room for. An entry that is not whole ends the reading.
    void add(const uint8_t* data, uint32_t entries, uint32_t bytes, uint32_t lost);

    // The totals since the last call as means a frame, one line for the frame and one for each scene's vertex and
    // fragment jobs that ran; then the totals start again. Nothing when nothing was added. A frame is a frame number
    // that a job of this process has: another process that draws (Razor's overlay does, a scene every frame) has frame
    // numbers of its own, and its jobs and frames are summed in a last line.
    std::vector<std::string> lines();

private:
    enum StageKind { kVertex, kFragment, kStages };
    struct Stage {
        uint32_t jobs = 0;
        uint32_t partial = 0;
        uint64_t core_us = 0;         // the jobs' times, summed over the cores
        uint64_t span_us = 0;         // each frame's first start to last end, summed over the frames
        bool span_open = false;       // a frame's jobs are being collected:
        uint32_t span_frame = 0;
        uint64_t span_first_us = 0;
        uint64_t span_last_us = 0;
        double share_us[3] = {};      // group 1: each share times its job's time
        uint64_t counts[4] = {};      // groups 2 and 3
    };

    void add_job(const LiveJob& job);
    void note_frame(uint32_t frame);
    void close_span(Stage& stage);
    std::string stage_line(uint32_t place, StageKind kind, const Stage& stage, uint32_t frames) const;

    uint32_t own_process_;
    uint32_t group_;
    bool added_ = false;
    struct FrameSeen {
        uint32_t number;
        uint32_t duration_us;
        uint32_t active_us;
    };
    std::vector<uint32_t> frames_;   // the frame numbers of this process's jobs, sorted
    std::vector<FrameSeen> frame_entries_;   // every frame entry: whose it is shows once the jobs are in
    Stage stages_[kPlaces][kStages];
    uint32_t firmware_jobs_ = 0;
    uint64_t firmware_us_ = 0;
    uint32_t peak_bytes_ = 0;
    uint32_t partial_renders_ = 0;
    uint32_t vertex_paused_ = 0;
    uint32_t lost_ = 0;              // entries Razor's buffer had no room for, and jobs of another group
    uint32_t other_jobs_ = 0;        // jobs of other processes
    uint64_t other_us_ = 0;          // and their times, summed over the cores
    uint32_t other_process_ = 0;     // one of them
};

}  // namespace jet2::gxm
