#pragma once
// Recording FrameLists (spec M17-D18; plan Task 32): --record-frames <first>-<last> with --record-dir <folder>.
//
// RecordingBackend wraps the host's real backend. It sees every frame the backend executes, in order, and keeps the
// state a frame needs in order to run alone: what textures are alive, the bytes of every sampled level, and which
// colour targets have been written. For a frame in the range it writes one file (frame_record.h) before the inner backend
// runs the frame, with the start state read at that moment: the texture bytes from its own shadow (the frames' texture
// commands carry every byte the game uploaded, so no renderer is asked), and the colour of every target the frame reads
// before it writes from the inner backend (Backend::read_color_image, which only GLES2 answers).
//
// A frame "reads" a target before writing it when:
//   - a pass begins on it without a colour clear (the pass keeps what the target held), or
//   - a draw samples it,
// and in either case no pass of this frame has written it yet and it was written by an earlier frame. A target no
// earlier pass wrote has no contents worth keeping: both renderers clear it on first use (rhi pass_clear.h), so the
// replay needs nothing from the recording for it.
//
// The shadow keeps every sampled level the game uploaded since frame 1, so a recording run holds the game's texture
// memory a second time. It is a developer tool for the PC (the recording renderer is GLES2 there); on the Vita it would
// not fit, and the Vita replays rather than records (host_native/frame_replay.cpp).
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include <rhi/rhi.h>

#include "cli.h"
#include "frame_record.h"

namespace host {

// The frames to record, inclusive; frame numbers start at 1 (the game's first presented frame).
struct RecordRange {
    uint64_t first = 0;
    uint64_t last = 0;
    bool contains(uint64_t frame) const { return frame >= first && frame <= last; }
};

// A range holds at most this many frames: each file is megabytes of the game's data.
inline constexpr uint64_t kMaxRecordedFrames = 10000;

// "" for a usable range, otherwise why not.
std::string check_record_range(const RecordRange& range);

// The range --record-frames named, if any.
std::optional<RecordRange> record_range_of(const Options& options);

// The frame numbers the FrameQueue must never drop (FrameQueue::keep): `probes` and every frame of `range`, sorted. A
// dropped frame would be missing from the recording and break the chain of start states.
std::vector<uint64_t> frames_to_keep(const std::vector<uint64_t>& probes, const std::optional<RecordRange>& range);

// Sets the frame queue up for the run's probed and recorded frames, once, before the first frame: keeps them
// (frames_to_keep of the options' --probe-frames and --record-frames) and, while recording, bounds how many
// recordings the queue lets go of. Kept frames are never dropped, and a queue that never waits for the render thread
// (the desktop default) would then grow with every frame the recorder is behind on, each holding its arena and draws,
// until memory ran out. FrameQueue::preserve_all() makes the game thread wait for the renderer's returned storage
// instead (a recording needs --deterministic, so the wait is not guest-visible). `producer_waits` is true when the
// queue already waits (a nonzero fresh-recording budget, jsrf-native's Vita default and --recording-budget), which
// preserve_all() would override. With --keep-every-frame (spec M17-D16) the queue drops no frame at all
// (FrameQueue::keep_every_frame, which keeps a budget the queue has).
void keep_frames_for_run(rhi::FrameQueue& queue, const Options& options, bool producer_waits);

// The state a recorder carries from frame to frame, and the capture of a frame's start state from it. Kept apart from
// the backend so tests drive it with a function for the colour.
class FrameRecorder {
public:
    // Supplies a target's colour like Backend::read_color_image.
    using ReadColour = std::function<bool(rhi::TextureId target, rhi::ColorImage& image, std::string& err)>;

    // The record of `frame`, whose start state is the state after every frame given to advance(). `read` is called for
    // each target the frame reads before it writes; a refusal makes that target "unavailable" with the reason.
    FrameRecord capture(const rhi::FrameList& frame, const ReadColour& read) const;

    // Moves the state past `frame`: its texture commands, and the targets its passes wrote.
    void advance(const rhi::FrameList& frame);

    size_t alive_textures() const { return textures_.size(); }

private:
    struct Shadow {
        rhi::TextureDesc desc;
        std::map<uint32_t, std::vector<uint8_t>> levels;   // sampled textures only: mip -> bytes
        bool written = false;                              // a colour target some pass has begun on
    };
    std::map<rhi::TextureId, Shadow> textures_;
    bool back_buffer_written_ = false;
};

using RecordLog = std::function<void(const std::string& line)>;

// `inner` wrapped so that each frame of `range` is recorded into `folder` first. Null with `err` set when `inner` is
// null, the range is unusable, or the folder is not a folder or is inside the repository (check_record_folder). `log`
// (may be empty) receives one line per frame written and a summary from report_statistics().
std::unique_ptr<rhi::Backend> create_recording_backend(std::unique_ptr<rhi::Backend> inner,
                                                       const std::filesystem::path& folder, const RecordRange& range,
                                                       RecordLog log, std::string& err);

}  // namespace host
