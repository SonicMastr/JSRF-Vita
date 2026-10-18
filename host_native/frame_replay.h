#pragma once
// Replaying recorded FrameLists (spec M17-D18; plan Task 32): --replay-dir <folder> on the native host.
//
// A replay runs the recordings of a folder (host_common/frame_record.h), in frame order, on the renderer the command
// line selects (--renderer gles2 or gxm on the Vita, null or gles2 on a PC), and probes each frame, so that the
// same frame can be drawn by two renderers from the same input and compared draw by draw.
//
// Before each recorded frame the replay executes one extra frame, the restore frame, that brings the renderer to the
// state the recording says the frame started from:
//   - textures alive in the renderer but not in the recording are destroyed, and textures of the recording the renderer
//     lacks are created (a texture that already is alive keeps its id: ids are never reused);
//   - every sampled texture the frame reads is given its recorded level bytes again;
//   - every surface the frame reads before writing gets its recorded colour back, by drawing the colour as a texture over
//     the whole surface with one pre-transformed, unblended, point-sampled quad (so the restore does not depend on any
//     feature the renderer under test may get wrong beyond sampling a texel at its centre).
// The restore frame is numbered 0, so no probe is taken of it. The recorded frame then runs under its own number.
//
// What a replay does not restore, because the recordings do not hold it (frame_record.h): depth and stencil, and the
// colour of a surface that was not read back. A frame whose recording says a surface's colour was unavailable is refused,
// by name, before anything of it is executed.
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include <rhi/rhi.h>

#include "cli.h"
#include "frame_record.h"

namespace host::native_host {

// One sampled level of a recording, held once and shared by every restore frame that uploads it, so a replay keeps a
// single copy of a heavy frame's levels (about 15 MiB) in the Vita's 40 MiB heap.
struct SharedLevel {
    rhi::TextureId id = 0;
    uint32_t mip = 0;
    std::shared_ptr<const std::vector<uint8_t>> bytes;
};

// Moves `record`'s sampled level bytes into shared buffers, in record order; the record's levels are left empty.
std::vector<SharedLevel> share_sampled_levels(host::FrameRecord& record);

// The ids of the temporary textures a restore frame draws colour from. Far above any id the game's recorder hands out
// (a counter from 1), and fresh for every use, because ids are never reused.
inline constexpr rhi::TextureId kRestoreTextureBase = 0xF0000000u;

// Follows the textures a renderer holds as recorded frames are replayed on it, and plans the restore frame of each.
class StartStateRestorer {
public:
    // The restore frame for `record`, or false with `err` set when the recording cannot be replayed on this renderer's
    // history: a surface's colour was unavailable, or the recording creates a texture this replay already created.
    bool restore_frame(const host::FrameRecord& record, rhi::FrameList& frame, std::string& err);
    // The same, uploading the sampled levels from `levels` (share_sampled_levels of the record) without copying them.
    bool restore_frame(const host::FrameRecord& record, const std::vector<SharedLevel>& levels, rhi::FrameList& frame,
                       std::string& err);

    // The renderer has executed the restore frame and then the recorded frame: move the follower past both.
    void executed(const host::FrameRecord& record);

    size_t alive_textures() const { return alive_.size(); }

private:
    std::map<rhi::TextureId, rhi::TextureDesc> alive_;    // what the renderer holds
    std::set<rhi::TextureId> destroyed_;                  // what it held and has destroyed: it cannot create them again
    uint32_t next_restore_texture_ = 0;
};

using ReplayLog = std::function<void(const std::string& line)>;

// ---- The draw-by-draw investigation of a probe difference (spec M17-D16, --replay-draws and --replay-describe) ----

// The probe number of recorded frame `frame` replayed through its first `draws` draws: frame * 100000 + draws, so
// frame_200000123.bmp is frame 2000 through draw 123 (draw counts stay below 100000).
inline constexpr uint64_t kDrawCutScale = 100000;
uint64_t draw_cut_frame_number(uint64_t frame, uint32_t draws);

// `frame` through its `draws`-th draw (counted from 1 in command order, across its passes), numbered `number`: every
// command before that draw, the draw, the end of its pass and the present. The later commands (draws, clears, passes
// and texture commands) are left out, so the probe shows the back buffer as the frame had drawn it by then. The arena
// is copied whole, so every range keeps its offset. `draws` is from 1 to the frame's draw count.
rhi::FrameList frame_through_draw(const rhi::FrameList& frame, size_t draws, uint64_t number);

// One log line for draw `index` (from 1) of `frame`, which pass `pass` (from 0) holds: the pass and its surface, the
// vertex path, the primitive and count, the fragment family, the textures, and the blend, depth, stencil and cull
// state.
std::string describe_draw(const rhi::FrameList& frame, size_t pass, size_t index, const rhi::DrawCall& draw);

// One log line for a clear of pass `pass` (from 0): the pass's own when `next_draw` is null ("pass <p> on <surface>
// begins, clearing ..."), else a Clear command before draw *next_draw ("pass <p> clears before draw <n>: ..."). What it
// clears: colour (r, g, b, a), depth z, stencil s, or nothing. A replay restores neither depth nor stencil, so these
// say whether a draw's depth and stencil tests meet a cleared value or what earlier frames left.
std::string describe_clear(const rhi::FrameList& frame, size_t pass, const size_t* next_draw, const rhi::ClearOp& clear);

struct ReplaySettings {
    // --replay-draws: after each recording, replay it again through each of these draws (ascending), each time from its
    // start state, probed under draw_cut_frame_number. A frame that creates or destroys textures cannot run twice.
    std::vector<uint32_t> draw_counts;
    bool describe = false;   // --replay-describe: one describe_draw line per draw of each recorded frame
    // Reads one recording file; empty for host::read_frame_record_file. The Vita reads the file outside its newlib heap
    // (vita/record_file.h), which would otherwise hold the file and the parsed record at once.
    std::function<bool(const std::filesystem::path&, host::FrameRecord&, std::string&)> read_record;
};

// The frame numbers of the recordings in `files` (named like frame_record_file_name), for GpuOptions::probe_frames.
std::vector<uint64_t> replay_probe_frames(const std::vector<std::filesystem::path>& files);

// The renderer options of a replay of `files`: every recorded frame probed (replay_probe_frames), and each cut of
// --replay-draws (draw_cut_frame_number), into --probe-dir,
// --gpu-vertices (a GLES2 replay of a frame with NV2A draws needs it, as the run that recorded the frame did) and the
// gxm options. The Vita's renderer memory floor is the host's to add (run_frame_replay). A replay never defers a
// missing GLES2 pair: deferral is for deterministic runs, where compiling would stall the run token.
rhi::GpuOptions replay_gpu_options(const host::Options& options, const std::vector<std::filesystem::path>& files);

// Replays `files` in the order given on `backend`: for each, reads it, executes its restore frame and then the frame,
// and then each cut `settings` asks for (its own restore frame first). One log line per frame. `replayed` counts the
// recordings that ran. False with `err` set at the first file that cannot be read or replayed, the first frame the
// renderer refuses, or a cut the frame cannot give; the frames before it stay executed.
bool replay_frames(rhi::Backend& backend, const std::vector<std::filesystem::path>& files, const ReplayLog& log,
                   uint64_t& replayed, std::string& err, const ReplaySettings& settings = {});

// The native host's --replay-dir: creates the renderer the options select, replays the folder and ends. Returns the
// process exit code: 0 when every frame ran, 1 otherwise (the log says why; --replay-draws also needs a folder that
// holds exactly one recording, because the cuts' probe numbers would interleave with a later frame's). The log must be
// open (host::log::init).
int run_frame_replay(const host::Options& options);

}  // namespace host::native_host
