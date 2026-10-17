#pragma once
// The bank collector, --gxm-identities (spec M17-D10 "Collection on the PC"; plan Task 22).
//
// A run with --renderer null --gxm-identities <folder> executes every frame on the null backend and, around it, runs
// the gxm renderer's own portable key derivation (rhi::gxm::m17::KeyDeriver) over every recorded draw. It writes one
// identity file per distinct program key, so the bank builder (tools/gxmbank, plan Task 24) knows what the routes the
// game ran need. Every piece of persistent state the derivation reads is kept from frame 1 on by the deriver itself
// (its texture table with alpha levels); the host keeps every frame (FrameQueue::preserve_all) and records NV2A vertex
// data (xd3d8::set_gpu_vertex_recording), exactly as the census does. Both states of every draw are derived: the
// normal keys and the --gxm-gles2-compat keys, so a compat run needs no extra collection (M17-D10). A bounded NV2A
// vertex key is written together with its strict key (M17-D11), because the renderer falls back to it on a bank miss.
//
// The identity files hold programs derived from the game, so the folder stays outside the repository (AGENTS rule 3):
// the command line refuses a folder inside it, and so does the backend factory.
//
// Identity file format, version 1. Text, LF line ends (CRLF is read), one field per line, in this order:
//
//   jsrf-gxm-identity 1                      the format line; a reader refuses another version
//   family: nv2a-vertex|fixed-vertex|combiner|stage
//   key: <hex>                               the key's canonical bytes, lower-case hex (rhi::gxm::m17::key_hex). This is the
//                                            authoritative content: encode_key's bytes (program_keys.h), which decode_key
//                                            reads back and tools/gxmbank mirrors. The miss file's "vertex <hex>" and
//                                            "fragment <hex>" lines (miss_policy.h) use the same hex, so a miss file
//                                            feeds the bank builder like an identity folder does
//                                            (tools/gxmbank --misses).
//   state: normal|compat|both                the derivation state of the first draw that produced the key: "both" when its
//                                            normal and compat keys are the same (every vertex key; a fragment key of a
//                                            draw whose texture reads do not depend on --gxm-gles2-compat). A collector
//                                            told CompatStates::NormalOnly writes "normal" for every fragment key.
//                                            Informational:
//                                            the bank holds every key either way, and a key first seen as "normal" that a
//                                            later draw also produced as "compat" is not rewritten.
//   fast-vertex-lowering: 0|1                kFastVertexLowering of the collecting build (gxm_build_identity.h). A bank
//                                            built from these keys must be built with the same value.
//   levers:                                  the M17-D12 lever states under measurement (--gxm-quantize-lod-bias and the
//                                            others), as "name=on|off" separated by spaces. Empty until a lever changes
//                                            emitted programs; written as a line with an empty value.
//   description: <text>                      one line for a person
//
// The file is named "<fnv64 hex>.gxmkey": hash_bytes (FNV-1a 64) of the key bytes in 16 lower-case hex digits, so one
// folder holds the keys of any number of routes and runs. It is written to "<name>.tmp" and renamed into place, so a
// reader never sees a partial file; a file that exists is never rewritten. If an existing file's key differs from the
// key the name was computed for, two keys share a 64-bit hash and the run stops with an error naming the file.
#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <unordered_set>
#include <vector>

#include <rhi/rhi.h>

#include "gxm/m17/program_keys.h"

namespace host {

inline constexpr const char* kIdentityFormatLine = "jsrf-gxm-identity 1";

enum class IdentityState { Normal, Compat, Both };

// The content of one identity file.
struct IdentityFile {
    rhi::gxm::m17::Family family = rhi::gxm::m17::Family::Nv2aVertex;
    std::vector<uint8_t> key_bytes;                 // encode_key's bytes
    IdentityState state = IdentityState::Both;
    uint32_t fast_vertex_lowering = 0;
    std::string levers;                             // "" while no lever is under measurement
    std::string description;
};

// "<16 hex digits of hash_bytes(key_bytes)>.gxmkey".
std::string identity_file_name(const std::vector<uint8_t>& key_bytes);
// The file's text, and the inverse. parse_identity_file is false with `err` set for a missing, repeated, reordered or
// malformed field and for another format version; `file` is changed only on success.
std::string format_identity_file(const IdentityFile& file);
bool parse_identity_file(const std::string& text, IdentityFile& file, std::string& err);

// A short line for a person, from the key.
std::string describe_key(const rhi::gxm::m17::VertexProgramKey& key);
std::string describe_key(const rhi::gxm::m17::FragmentProgramKey& key);

// True when `path` lies inside a checkout of the repository: it, or one of its ancestors, holds a ".git" (a directory,
// or the file of a linked worktree) or both AGENTS.md and CMakePresets.json (a source archive). Symbolic links and
// "..", and a path that does not exist yet, are resolved first (the part that exists is canonicalised).
bool path_is_inside_repository(const std::filesystem::path& path);

// Which --gxm-gles2-compat states a collector derives for every draw. A game route is collected in both, so a compat
// comparison run needs no second collection (M17-D10). A run that never sets the option (the device fixtures,
// apps/gxm_smoke) needs the normal keys only, and a bank with the compat-only keys would carry programs nothing looks up.
enum class CompatStates { Both, NormalOnly };

// What a collector has seen.
struct GxmIdentityCounts {
    std::array<uint64_t, 4> keys{};       // distinct keys of the run, by Family (the enum's numbers)
    uint64_t written = 0;                 // files created by this run
    uint64_t already_present = 0;         // distinct keys whose file existed already (an earlier run)
    uint64_t draws = 0;
    uint64_t frames = 0;
};

// The observer. It is separate from the backend so tests drive it directly.
class GxmIdentityCollector {
public:
    // `folder` must exist (the command line checks that); `fast_vertex_lowering` is recorded in every file written.
    GxmIdentityCollector(std::filesystem::path folder, uint32_t fast_vertex_lowering,
                         CompatStates compat_states = CompatStates::Both);

    // Derives and records the keys of every draw of `frame`, in the order the renderer derives them (renderer_vita.cpp
    // execute(), steps 2-5 and 9): every texture create and update of the frame first (KeyDeriver::apply_uploads), then
    // each draw, then the frame's destroys (apply_destroys). A frame that updates a texture after a draw that samples it
    // is therefore keyed by the new texels, as the device keys it. False with `err` set when a file cannot be written or
    // two keys collide; the collector is unusable afterwards.
    bool observe(const rhi::FrameList& frame, std::string& err);

    const GxmIdentityCounts& counts() const { return counts_; }
    // "gxm identities: <folder>: 123 keys (nv2a-vertex 40, fixed-vertex 3, combiner 60, stage 20), 5 files written, ..."
    std::string summary() const;

private:
    template <class Key>
    bool record(const Key& key, IdentityState state, std::string& err);
    bool write_file(const std::vector<uint8_t>& bytes, const IdentityFile& file, std::string& err);

    std::filesystem::path folder_;
    uint32_t fast_vertex_lowering_;
    CompatStates compat_states_;
    rhi::gxm::m17::KeyDeriver deriver_;
    std::unordered_set<std::string> seen_;   // the encoded bytes of every key recorded in this run
    GxmIdentityCounts counts_;
    bool failed_ = false;
};

// The collector as a backend: the null backend's validation and texture bookkeeping, then the observer
// (family name "null-gxm-identities"). Null with `err` set when `folder` is inside the repository or is not a folder.
// report_statistics() logs the collector's summary line.
std::unique_ptr<rhi::Backend> create_gxm_identity_backend(const std::filesystem::path& folder, std::string& err);

}  // namespace host
