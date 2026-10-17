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
#include <set>
#include <string>
#include <vector>

#include <rhi/rhi.h>

#include "cli.h"
#include "frame_record.h"

namespace host::native_host {

// The ids of the temporary textures a restore frame draws colour from. Far above any id the game's recorder hands out
// (a counter from 1), and fresh for every use, because ids are never reused.
inline constexpr rhi::TextureId kRestoreTextureBase = 0xF0000000u;

// Follows the textures a renderer holds as recorded frames are replayed on it, and plans the restore frame of each.
class StartStateRestorer {
public:
    // The restore frame for `record`, or false with `err` set when the recording cannot be replayed on this renderer's
    // history: a surface's colour was unavailable, or the recording creates a texture this replay already created.
    bool restore_frame(const host::FrameRecord& record, rhi::FrameList& frame, std::string& err);

    // The renderer has executed the restore frame and then the recorded frame: move the follower past both.
    void executed(const host::FrameRecord& record);

    size_t alive_textures() const { return alive_.size(); }

private:
    std::map<rhi::TextureId, rhi::TextureDesc> alive_;    // what the renderer holds
    std::set<rhi::TextureId> destroyed_;                  // what it held and has destroyed: it cannot create them again
    uint32_t next_restore_texture_ = 0;
};

using ReplayLog = std::function<void(const std::string& line)>;

// The frame numbers of the recordings in `files` (named like frame_record_file_name), for GpuOptions::probe_frames.
std::vector<uint64_t> replay_probe_frames(const std::vector<std::filesystem::path>& files);

// Replays `files` in the order given on `backend`: for each, reads it, executes its restore frame and then the frame. One
// log line per frame. `replayed` counts the frames that ran. False with `err` set at the first file that cannot be read
// or replayed, or the first frame the renderer refuses; the frames before it stay executed.
bool replay_frames(rhi::Backend& backend, const std::vector<std::filesystem::path>& files, const ReplayLog& log,
                   uint64_t& replayed, std::string& err);

// The native host's --replay-dir: creates the renderer the options select, replays the folder and ends. Returns the
// process exit code: 0 when every frame ran, 1 otherwise (the log says why). The log must be open (host::log::init).
int run_frame_replay(const host::Options& options);

}  // namespace host::native_host
