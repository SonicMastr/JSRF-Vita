#pragma once
// xshader's fast path (spec M3b §4.5 "Cost", risk M3b-R1): the same NV2A rules as run() (facts note §4), applied to
// many vertices at once. The title runs about 29k interpreted vertices a frame (facts §10), so the per-instruction work
// run() repeats for every vertex (choosing the op, finding each source, applying the destination rules) is done once
// per program by prepare(), and run_batch() then applies each instruction to a block of kBatchLanes vertices before
// moving to the next, as straight loops of float math over the block.
//
// run() stays the reference: tests/xshader/test_batch.cpp checks that run_batch gives run's results bit for bit.
//
// Thread safety: run_batch only reads the PreparedProgram and the constants, and writes only its own outputs and the
// BatchWorkspace it is given. Several threads may run the same program on different vertex ranges at once, each with
// its own workspace, as long as nobody changes the program or the constants meanwhile.
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "xshader/xshader.h"

namespace xshader {

// How many vertices one block runs side by side. Each register is stored as four component rows of this many floats
// (component k of the block's vertex i is row k, element i), so the compiler can vectorise every row loop.
constexpr size_t kBatchLanes = 32;

// Where a prepared source reads. Input and Constant are the instruction's shared slots (facts §3: one input and one
// constant per instruction), resolved here so run_batch never looks at the instruction's raw fields.
enum class SourceFile : uint8_t { Temp, Input, Constant, RelativeConstant };

struct PreparedSource {
    SourceFile file = SourceFile::Temp;
    // r0-r12 (Temp), v0-v15 (Input), the constant slot 0-191 (Constant), or for RelativeConstant the slot before a0.x
    // is added (constant_index + 96); slots outside 0-191 then read (0, 0, 0, 0) (facts §4).
    int16_t index = 0;
    uint8_t swizzle[4] = {0, 1, 2, 3};   // the component that feeds component k
    bool negate = false;
    // Constant only: which of the program's broadcast registers holds this source's value (swizzled, negated) in
    // every lane. run_batch fills them once per call: the constants cannot change during a call.
    int16_t broadcast = -1;
};

// One instruction with the NV2A's destination rules already applied (facts §3 "Destinations per instruction"; run()
// applies the same rules as it goes).
struct PreparedInstruction {
    MacOp mac = MacOp::Nop;
    IluOp ilu = IluOp::Nop;
    PreparedSource a, b, c;
    bool reads_a = false, reads_b = false, reads_c = false;   // the sources the ops read (nv2a_ops.h mac_reads_*)
    int8_t mac_temp = -1;              // the temp the MAC writes, or -1: none (no mask, ARL, a paired write to r1)
    uint8_t mac_mask = 0;
    bool writes_a0 = false;            // ARL
    int8_t ilu_temp = -1;              // the temp the ILU writes (r1 when paired, r[OUT_R] when alone), or -1
    uint8_t ilu_mask = 0;
    Output output = Output::None;      // the output register, written with the result of the unit output_from_ilu
    uint8_t output_mask = 0;           // names (an idle unit's result is (0, 0, 0, 0), as in run())
    bool output_from_ilu = false;
};

struct PreparedProgram {
    std::vector<PreparedInstruction> code;   // what run() executes: up to and including the first END
    const char* unsupported = nullptr;       // the name run() reports for the first op it refuses, or null
    uint16_t inputs_read = 0;                // bit n: some instruction reads v[n]
    uint16_t outputs_written = 0;            // bit n: some instruction writes Output(n)
    // Which components (NV2A mask order, x = 8) must hold their start value (facts §4 "Register file at entry"),
    // so run_batch sets only those. temp_start[n]: the components of r[n] that some instruction reads before any
    // instruction writes them, plus for r12 (oPos, which is copied out) the ones nothing writes; set for every block.
    // output_start[n]: the components of a written output that nothing writes; set once per call.
    uint8_t temp_start[13] = {};
    uint8_t output_start[11] = {};
    bool uses_a0 = false;                    // ARL or a relative constant read
    uint16_t broadcast_count = 0;            // Constant sources (PreparedSource::broadcast)
};

// Resolves `program` (from decode(), or built by hand as the tests do) once. Call it when the program is created.
PreparedProgram prepare(const Program& program);

// Scratch space for run_batch: the register file of one block (about 24 KB, so it lives on the heap rather than on a
// guest thread's stack). One per thread; reuse it across calls.
class BatchWorkspace {
public:
    BatchWorkspace();
    ~BatchWorkspace();
    BatchWorkspace(const BatchWorkspace&) = delete;
    BatchWorkspace& operator=(const BatchWorkspace&) = delete;

    struct State;   // defined in batch.cpp
    State& state() { return *state_; }

private:
    std::unique_ptr<State> state_;
};

// Runs `program` for `count` vertices: out[i] is what run() gives for in[i], bit for bit (NaN payloads aside). False,
// with *unsupported set as run() sets it, when the program uses an op run() refuses; `out` is then unspecified.
// `unsupported` may be null.
bool run_batch(const PreparedProgram& program, const float (&constants)[192][4], const VertexIn* in, size_t count,
               VertexOut* out, BatchWorkspace& workspace, const char** unsupported);

// Like run_batch, also exporting raw oPts.x for each vertex in a separate
// count-element buffer. Both output buffers are unspecified on failure;
// when count is zero they may be null. Ordinary batch calls store no points.
bool run_batch_with_point_sizes(const PreparedProgram& program, const float (&constants)[192][4],
                               const VertexIn* in, size_t count, VertexOut* out, float* point_sizes,
                               BatchWorkspace& workspace, const char** unsupported);

}  // namespace xshader
