// The fixture of the Task 30 shim tests (plan Task 30; spec M17-D4 to D6, D9a to D11): a libgxm session through the shim
// with a Device laid out the way the renderer's pools are (frame slots, texture arena with the constant block, the
// sequential index buffer, the resident bank), a bank of fake programs whose reflection the shim answers, and builders
// for the draws the tests record.
//
// The pools here are the size a test needs, not the census sizes of spec M17-D3; the Device fields and the memory kinds
// are the real ones. Device_vita (plan Task 26) will fill the same Device from its own allocations.
#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "gxm/m17/bank_format.h"
#include "gxm/m17/miss_policy.h"
#include "gxm/m17/program_keys.h"
#include "gxm/m17/statistics.h"
#include "gxm/m17/texture_arena.h"
#include "gxm/m17/vertex_inputs.h"
#include "gxm/m17/vita/device.h"
#include "gxm/m17/vita/draw_vita.h"
#include "gxm/m17/vita/program_cache_vita.h"
#include "gxm/m17/vita/texture_arena_vita.h"
#include "gxm_shim.h"
#include "gxm_test_session.h"

// Gives the shim a model for a program that lives inside the bank's memory (shim_make_program makes its own memory).
// Defined in draw_fixture.cpp, which may use the shim's internals.
void shim_attach_program(const void* address, const ShimProgramSpec& spec);

namespace t30 {

// A fake program of `kind`: the "GXP" magic, a size, and the parameters the renderer looks up by name.
ShimProgramSpec vertex_spec(const std::vector<std::string>& attribute_names, bool nv2a_defaults, bool points = false);
ShimProgramSpec fragment_spec();

// The bank under construction: add the programs the draws will ask for, then load it into a fixture.
class TestBank {
public:
    TestBank();
    // The vertex program a draw with these keys and inputs needs, and its fragment program. Safe to call twice.
    void add(const rhi::gxm::m17::DrawKeys& keys, const rhi::gxm::m17::VertexInputs& inputs);
    void add_vertex(const rhi::gxm::m17::VertexProgramKey& key, const rhi::gxm::m17::VertexInputs& inputs);
    void add_fragment(const rhi::gxm::m17::FragmentProgramKey& key);
    // Drops what a test wants missing from a bank that otherwise has it (the policy tests).
    rhi::gxm::m17::BuildIdentity identity;

private:
    friend struct Fixture;
    struct VertexEntry {
        rhi::gxm::m17::VertexProgramKey key;
        ShimProgramSpec spec;
    };
    std::vector<VertexEntry> vertices_;
    std::vector<rhi::gxm::m17::FragmentProgramKey> fragments_;
    std::vector<std::vector<uint8_t>> encoded_;   // keys already added (vertex and fragment), to skip repeats
};

struct Fixture {
    Session session;
    rhi::gxm::m17::vita::Device device;
    std::vector<uint8_t> bank_bytes;
    std::optional<rhi::gxm::m17::BankView> bank;
    rhi::gxm::m17::BackendStats stats;
    rhi::gxm::m17::MissLog misses;
    // The key ids of the program caches a test makes over this fixture (ProgramCache's KeyTable).
    rhi::gxm::m17::KeyTable keys;
    std::vector<std::string> log_lines;
    SceGxmColorSurface color_surface{};

    Fixture();

    // libgxm session and the Device's memory. Call once.
    void open();
    // Builds the bank file from `bank`, copies it into Device::bank and opens a view; attaches the shim models.
    void load_bank(const TestBank& bank);

    rhi::gxm::m17::vita::Span allocate(const char* name, SceKernelMemBlockType type, uint32_t bytes, bool map);
    // A frame arena the way the Vita host and create_device make one (spec M17-D5a item 1): a USER_RW_UNCACHE memblock
    // of `block_bytes`, mapped READ and listed in Device::frame_arenas, whose last 4 KiB page is the overfetch guard.
    // Returns the block to bind a FrameList to.
    rhi::ArenaBlock add_frame_arena(uint32_t block_bytes);

    void begin_scene();
    // Ends the open scene with the fragment notification {serials.word, serials.next} and advances the serials the way
    // the renderer does: submitted = next++ (spec M17-D2).
    uint32_t end_scene();
    // The index of the first recorded call at or after `from` whose name matches, or SIZE_MAX.
    static size_t first(const char* name, size_t from = 0) { return shim_find(name, from); }
};

// How many recorded calls from index `from` on are named `name`.
size_t count_calls(const char* name, size_t from = 0);
// Every recorded call from `from` on named `name`.
std::vector<GxmCall> calls_named(const char* name, size_t from = 0);
// The attributes / streams CreateVertexProgram was asked for (blobs of arguments 2 and 4).
std::vector<SceGxmVertexAttribute> attributes_of(const GxmCall& create);
std::vector<SceGxmVertexStream> streams_of(const GxmCall& create);

// ---- draws ----

// A fixed-function draw of `vertices` triangles' worth of vertices: position Float3 + diffuse D3DCOLOR + UV0 Float2
// (stride 24), no texture, stage program with the given alpha compare.
rhi::DrawCall fixed_draw(rhi::FrameList& frame, uint32_t vertex_count = 3);

// An NV2A program reading registers 0 and 3 and constant c[1] (mov oPos, v0 ; mov oD0, v3 ; mov oD1, c[1]), the strict
// lowering, and with `bounded` the bounded lowering as well (VertexArithmetic::Bounded, as an FVL build records it).
std::shared_ptr<const rhi::VertexProgramSnapshot> nv2a_snapshot(bool bounded = false);
// An NV2A draw of `vertex_count` vertices with that program: position Float4 at 0, "normal" (register 3) Float4 at 16, stride
// 32, the draw data built with `generation` as its constant generation (0: unknown).
rhi::DrawCall nv2a_draw(rhi::FrameList& frame, const std::shared_ptr<const rhi::VertexProgramSnapshot>& snapshot,
                        uint64_t generation, uint32_t vertex_count = 3);

// The inputs a draw's vertex program is patched with, as the renderer works them out.
rhi::gxm::m17::VertexInputs inputs_of(const rhi::DrawCall& call, const rhi::gxm::m17::DrawKeys& keys);

// A frame with one pass on the back buffer and the draws `fill` adds. Frame numbers count up. With `block` the frame
// records into it (FrameList::bind_block), as a recording the Vita's queue lent a frame arena.
rhi::FrameList make_frame(const std::function<void(rhi::FrameList&)>& fill, const rhi::ArenaBlock* block = nullptr);

// A draw's whole path through the Vita core, in the order the renderer will walk a frame (plan Task 31): the programs a
// frame needs are put in the bank first (expect), then the core is started (start) and frames are run.
struct Rig {
    Fixture f;
    TestBank bank;
    // The emitter derives each draw's keys with this one (its table is the cache's); expect() collects with its own,
    // walking the frames it is given in order, as the bank builder's collector would have.
    rhi::gxm::m17::KeyDeriver deriver;
    rhi::gxm::m17::KeyDeriver expect_deriver;
    rhi::gxm::m17::vita::ProgramCacheConfig cache_config;
    rhi::gxm::m17::vita::DrawEmitterConfig emitter_config;
    std::unique_ptr<rhi::gxm::m17::vita::GxmNotifications> notifications;
    std::unique_ptr<rhi::gxm::m17::TextureArena> arena;
    std::unique_ptr<rhi::gxm::m17::vita::ProgramCache> cache;
    std::unique_ptr<rhi::gxm::m17::vita::DrawEmitter> emitter;

    Rig();
    // Adds the programs every draw of `frame` needs to the bank, as the bank builder would have collected them.
    void expect(const rhi::FrameList& frame);
    // Loads the bank and starts the cache, the texture arena and the emitter.
    bool start(std::string& err);
    // One frame: validates the texture commands, then begins the frame, and per pass a scene; draws and texture commands
    // run in command order. Stops at the first failure.
    bool run(const rhi::FrameList& frame, std::string& err);
};

// ---- small helpers the Task 30 tests share ----

inline std::string describe(const std::vector<std::string>& lines) {
    std::string text;
    for (const std::string& line : lines) text += "\n  " + line;
    return text;
}

// Fails the test when the shim recorded a violation of the SDK's documented rules.
inline void require_clean() {
    const std::vector<std::string> violations = shim_violations();
    require(violations.empty(), "the shim recorded violations:" + describe(violations));
}

inline bool contains(const std::string& text, const char* needle) { return text.find(needle) != std::string::npos; }

}  // namespace t30
