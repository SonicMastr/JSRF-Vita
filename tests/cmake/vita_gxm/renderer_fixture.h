// The fixture of the Task 31 shim tests (plan Task 31; spec M17-D4, D11, D16, D22): the whole gxm renderer, created through
// rhi::create_gxm_renderer against the recording shim, with a bank FILE on disk like the one a user installs, and the
// synthetic FrameLists the tests run through it.
//
// The bank's programs are fake GXPs ("GXP\0" and an id) whose reflection the shim answers by id (shim_define_program_by_id),
// because the renderer copies the bank into a memory block the test cannot see before it creates the device.
#pragma once

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include <rhi/gxm_renderer.h>
#include <rhi/rhi.h>

#include "draw_fixture.h"
#include "gxm/m17/bank_format.h"
#include "gxm/m17/program_keys.h"

namespace t31 {

// Collects the programs frames need, the way the bank builder collects them from a route, and writes the bank file.
class BankFile {
public:
    BankFile();
    ~BankFile();
    BankFile(const BankFile&) = delete;
    BankFile& operator=(const BankFile&) = delete;

    // Adds the vertex and fragment programs every draw of `frame` needs (with the deriver's state carried across
    // frames, as the renderer's is). `compat` is --gxm-gles2-compat.
    void expect(const rhi::FrameList& frame, bool compat = false);
    // Writes the file (the five synthetic programs included) and defines the shim's models for its programs. Call after
    // shim_reset(), before the renderer is created. Returns the path.
    const std::string& write();

    rhi::gxm::m17::BuildIdentity identity;
    // A test that wants a broken bank: bytes appended after the file, or a program whose bytes are not a GXP.
    bool corrupt_first_program = false;

    const std::string& path() const { return path_; }

private:
    struct Vertex {
        rhi::gxm::m17::VertexProgramKey key;
        std::vector<std::string> names;
        bool nv2a = false;
        bool points = false;
    };
    rhi::gxm::m17::KeyDeriver deriver_;
    std::vector<Vertex> vertices_;
    std::vector<rhi::gxm::m17::FragmentProgramKey> fragments_;
    std::vector<std::vector<uint8_t>> seen_;
    std::string path_;
};

// A renderer under test: options, the bank, the log, and the temporary miss file.
struct Rig {
    rhi::GpuOptions options;
    BankFile bank;
    std::vector<std::string> log;
    std::string err;
    std::unique_ptr<rhi::Backend> renderer;
    std::string miss_path;

    Rig();
    ~Rig();
    Rig(const Rig&) = delete;
    Rig& operator=(const Rig&) = delete;

    // shim_reset() has run (the constructor); writes the bank and creates the renderer.
    bool create();
    void create_ok();
    // The miss file's lines, empty when there is none.
    std::vector<std::string> miss_lines() const;
    // The log lines that start with `prefix`.
    std::vector<std::string> log_with(const std::string& prefix) const;
};

// ---- frames ----

// Frame numbers count up from 1 per process of the tests; `number` overrides.
// The frame of the end-to-end test: a texture, a 640x480 colour target (no depth texture), a pass on the target with a
// fixed-function draw, then a pass on the back buffer with a leading clear, a stage draw sampling the texture, a stage
// draw sampling the target, a combiner NV2A draw, a clear in the middle of the pass and a last draw, then the present.
// With `block` the frame records into it, as a recording on one of the Vita's frame arenas (spec M17-D5a).
rhi::FrameList synthetic_frame(uint64_t number, const rhi::ArenaBlock* block = nullptr);
// The same without resources: the target and texture of an earlier synthetic_frame still exist.
rhi::FrameList later_frame(uint64_t number);
// A frame whose only pass has one fixed-function draw with an alpha test the bank does not know (a fragment miss).
rhi::FrameList fragment_miss_frame(uint64_t number);
// A frame whose only pass has one lit fixed-function draw (a vertex miss).
rhi::FrameList vertex_miss_frame(uint64_t number);

// The names of the recorded calls from index `from` on.
std::vector<std::string> call_names(size_t from = 0);

}  // namespace t31
