#pragma once
// FrameList record and replay, the file format (spec M17-D18; plan Task 32).
//
// A recording is one file per executed frame. It holds the frame's rhi::FrameList with every command and payload, and
// what a renderer needs to run that frame on its own, without the frames before it:
//   - the descriptions of every texture alive when the frame started (their ids and sizes);
//   - the level bytes of every sampled texture the frame's draws read, as they were when the frame started;
//   - the colour contents of every target the frame reads before it writes, as the recording renderer left them.
// Replay (host_native/frame_replay.cpp) rebuilds that start state on any renderer with one extra frame, then runs the
// recorded frame and probes it, so a draw-by-draw difference between two renderers can be investigated on identical
// input.
//
// The limits are part of the design (M17-D18) and the reasons recordings stay narrow:
//   - Colour only. The colour comes from Backend::read_color_image, which only GLES2 on the PC answers, because
//     OpenGL ES 2.0 cannot read a depth renderbuffer. Depth and stencil are not recorded and not restored: a replayed
//     frame is exact only when every pass on a surface clears depth and stencil before using them.
//   - History the recording renderer did not produce cannot be replayed. A target the frame reads before writing, on
//     a renderer that cannot read colour back (--renderer null, SDL GPU), is stored as "unavailable" with the reason,
//     and replay refuses that frame by name instead of drawing from invented colour.
//   - A target or the back buffer that no earlier pass ever wrote needs no colour: both renderers clear such a
//     surface on first use (pass_clear.h), and so does the replay.
//   - The files hold game data (textures, vertices, colour). They stay outside the repository (AGENTS rule 3): the
//     command line and the recording backend refuse a folder inside it.
//
// File format, version 1. All integers are little-endian, floats are their IEEE bit patterns, and every field is
// written one by one (never a struct dump), in the order of the functions in frame_record.cpp:
//
//   magic[8] "JSRFFREC"; u32 format version; the recorder's BuildIdentity (emitter SHA-256[32], u32 bank format,
//   u32 fast-vertex-lowering, u32 Cg options mask: informational, replay logs it and does not refuse a different one);
//   u64 frame number; the alive textures; the sampled textures' levels; the target colours; the NV2A vertex programs
//   the frame's draws share; the arena; the commands, each with its record; u64 checksum (rhi::gxm::m17::hash_bytes of
//   every byte before it).
// A reader checks the magic, then the version (another version is refused by name), then the checksum, then parses
// with every length checked against the bytes left, and finally runs rhi::validate on the frame it built.
#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include <rhi/rhi.h>

#include "gxm/m17/bank_format.h"

namespace host {

inline constexpr char kFrameRecordMagic[8] = {'J', 'S', 'R', 'F', 'F', 'R', 'E', 'C'};
inline constexpr uint32_t kFrameRecordFormat = 1;

// The surface id of the back buffer in a target list (a TextureId of 0 is "no texture" everywhere in rhi).
inline constexpr rhi::TextureId kBackBufferTarget = 0;
// The back buffer's size: the Xbox frame, as the GLES2 and gxm renderers hold it.
inline constexpr uint32_t kBackBufferWidth = 640, kBackBufferHeight = 480;

// A texture that was alive when the frame started.
struct StartTexture {
    rhi::TextureId id = 0;
    rhi::TextureDesc desc;
};

// One mip level's tightly packed bytes (rhi::texture_level_size of the texture's description).
struct TextureLevel {
    uint32_t mip = 0;
    std::vector<uint8_t> bytes;
};

// A sampled texture the frame's draws read, with every level uploaded before the frame started. A level the game
// never uploaded is absent.
struct SampledTexture {
    rhi::TextureId id = 0;
    std::vector<TextureLevel> levels;
};

// A target's colour at frame start: RGBA8, rows top first, tightly packed. `unavailable` is empty when `rgba` holds the
// colour, and otherwise says why the recording renderer could not supply it (rgba is then empty).
struct TargetColour {
    rhi::TextureId id = kBackBufferTarget;
    uint32_t width = 0, height = 0;
    std::string unavailable;
    std::vector<uint8_t> rgba;
};

struct FrameRecord {
    rhi::gxm::m17::BuildIdentity recorder;
    std::vector<StartTexture> alive;         // by id
    std::vector<SampledTexture> sampled;     // by id
    std::vector<TargetColour> targets;       // in the order the frame first needs them
    rhi::FrameList frame;

    uint64_t frame_number() const { return frame.frame_number(); }
};

// The record as file bytes. Empty with `err` set when the frame cannot be written: an NV2A draw whose vertex program
// has no microcode, or a record the format cannot hold.
std::vector<uint8_t> serialize_frame_record(const FrameRecord& record, std::string& err);

// The bytes serialize_frame_record writes for a record that holds `frame` with no start state and a zero identity,
// without copying the frame: what the frame digest log hashes (frame_digest.h, spec M18-D10).
std::vector<uint8_t> serialize_frame_alone(const rhi::FrameList& frame, std::string& err);

// The inverse. False with `err` set, and `record` untouched, for a file that is not a recording, is of another format
// version, fails its checksum, is truncated or malformed, names a value this build does not know, or holds a frame
// that fails rhi::validate. NV2A vertex programs are rebuilt from their microcode with this build's lowering.
bool parse_frame_record(const uint8_t* bytes, size_t size, FrameRecord& record, std::string& err);

// "" when the two frames are the same command for command and byte for byte: the same commands, pass targets and
// clears, texture records (an update's bytes, not where they sit), draws with every field, and the whole arena. Floats
// compare by their bits. Otherwise the first difference, in words.
std::string compare_frames(const rhi::FrameList& a, const rhi::FrameList& b);

// "frame_<16 decimal digits>.jfrec": sorting names sorts frames.
std::string frame_record_file_name(uint64_t frame_number);

// The frame number a recording file name spells (the name must be exactly frame_record_file_name's spelling), or none.
std::optional<uint64_t> frame_record_file_number(const std::string& file_name);

// The recordings in `folder`, by frame number: files named like frame_record_file_name, in ascending order. False
// with `err` set when the folder cannot be read; other files in it are left alone.
bool list_frame_records(const std::filesystem::path& folder, std::vector<std::filesystem::path>& files,
                        std::string& err);

// Reads and parses one file.
bool read_frame_record_file(const std::filesystem::path& file, FrameRecord& record, std::string& err);

// Whether `folder` can take recordings: it is a folder, and it is outside the repository (the files hold game data, AGENTS
// rule 3). False with `err` set otherwise.
bool check_record_folder(const std::filesystem::path& folder, std::string& err);

// Writes `record` to `folder` under its file name, through "<name>.tmp" and a rename, so a reader never sees half a file.
// Refuses a folder inside the repository (rule 3). False with `err` set on any failure.
bool write_frame_record_file(const std::filesystem::path& folder, const FrameRecord& record, std::string& err);

}  // namespace host
