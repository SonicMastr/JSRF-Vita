#pragma once
// M16-D3: immutable host-owned program/constant snapshots. Vertex bytes stay
// in DrawCall::vertices, copied into the owning frame arena before enqueue.
#include <array>
#include <atomic>
#include <memory>
#include <xshader/glsl_vertex.h>
#include <xshader/batch.h>
#include <xshader/native_vertex.h>
#include "rhi/draw_types.h"
#include "rhi/vertex_constants.h"
#include "rhi/vertex_bounds.h"

namespace rhi {
// Bounded vertex arithmetic (xshader/gpu_vertex.h VertexArithmetic): true when
// every float lane the layout reads, in vertices [0, count), passes
// xshader::vertex_value_bounded. Normalized-byte attributes are within [0, 1]
// and are not read. One pass over the bytes, without branching per value
// (VertexBoundsScan, rhi/vertex_bounds.h).
bool vertex_attributes_bounded(const uint8_t* vertices, size_t count, const VertexLayout& layout);
// The same proof for a compacted indexed draw (xd3d8 IndexedVertices), whose
// GPU vertices are vertices order[0], ..., order[count - 1] of `vertices`
// (layout.stride bytes apart): exactly those are read, whatever the vertices
// between them hold.
bool vertex_attributes_bounded(const uint8_t* vertices, const uint16_t* order, size_t count,
                               const VertexLayout& layout);

// Copies the constant rows `slots[0..count)` of `constants` to `out[0..count)` and returns the largest sign-cleared lane
// word among them (0 for none): a draw's rows are bounded (xshader::kBoundedMagnitudeBits) exactly when that word is at
// most the limit. One pass writes the rows and takes the verdict, where a copy and a second pass over the copy took two
// (spec M22-D1, the recorder trim: VertexDrawData::note_rows was 1.04 ms a frame of the recorder at heavy, the copy 2.0).
// On ARMv7 each row moves as one 16-byte NEON load and store, and the destination's lines are hinted ahead of the stores
// (a pool slot is cold memory: the Razor census put the copy at about 8 microseconds a draw, DRAM latency, not work).
// Pure loads, stores and integer operations: a signalling NaN in a row is neither quieted nor flagged.
uint32_t gather_constant_rows(const float (&constants)[192][4], const uint8_t* slots, size_t count,
                              std::array<float, 4>* out);

class VertexProgramSnapshot {
public:
    static std::shared_ptr<const VertexProgramSnapshot> create(const xshader::Program&,
        const xshader::VertexGlslLimits&, std::string& reason, xshader::NativeVertexKernel kernel = nullptr);
    // Own exactly the XVS header's word count, including words after END.
    // Offline banks must match these bytes, rather than only decoded IR.
    static std::shared_ptr<const VertexProgramSnapshot> create_microcode(const uint32_t* words, size_t word_count,
        const xshader::VertexGlslLimits&, std::string& reason, xshader::NativeVertexKernel kernel = nullptr);
    const std::vector<uint32_t>& microcode() const { return microcode_; }
    const std::vector<uint8_t>& used_inputs() const { return used_inputs_; }
    const xshader::Program& program() const { return program_; }
    // The strict lowering: production source identity and every binding list.
    const xshader::VertexGlsl& lowered() const { return lowered_; }
    // Built only when the limits ask for VertexArithmetic::Bounded; it has the
    // same inputs and constants as lowered(). VertexDrawData selects it.
    const xshader::VertexGlsl* bounded_lowering() const { return has_bounded_ ? &bounded_ : nullptr; }
    const xshader::PreparedProgram& prepared() const { return prepared_; }
    xshader::NativeVertexKernel native_kernel() const { return native_kernel_; }
    // Whether an instruction writes oD0.w. A program that never does leaves the NV2A's default diffuse alpha, 1, at
    // every vertex (xshader VertexOut, glsl_vertex.cpp kEntryInitialization: nv_d0 starts (0, 0, 0, 1)); spec M18-D4.15.
    bool writes_diffuse_alpha() const { return writes_diffuse_alpha_; }
    // Explicit reference diagnostic only. GPU execution never calls this
    // interval proof, including while creating a shader snapshot.
    bool binding_bounds_sufficient() const;
private:
    VertexProgramSnapshot(xshader::Program program, xshader::VertexGlsl lowered, xshader::NativeVertexKernel kernel,
                          std::vector<uint32_t> microcode = {});
    static std::shared_ptr<const VertexProgramSnapshot> create_lowered(xshader::Program program,
        const xshader::VertexGlslLimits&, std::string& reason, xshader::NativeVertexKernel,
        std::vector<uint32_t> microcode);
    xshader::Program program_;
    xshader::VertexGlsl lowered_;
    xshader::VertexGlsl bounded_;
    bool has_bounded_ = false;
    xshader::PreparedProgram prepared_;
    // Caller supplies only a static kernel verified by full microcode equality
    // (M16-D6); no guest pointer or shader-handle lifetime reaches the renderer.
    xshader::NativeVertexKernel native_kernel_ = nullptr;
    std::vector<uint32_t> microcode_;
    std::vector<uint8_t> used_inputs_; // all referenced v registers, including undeclared zero inputs
    bool writes_diffuse_alpha_ = true;
};

// The constant rows a draw binds, in its program's binding order (VertexDrawData::constants): a view over storage the
// draw owns, which is a vector for a draw made with the heap and its pool slot for one made by VertexDrawDataPool
// (spec M18-D4a item 1). It reads like the vector it replaced, so every reader compiles unchanged.
class ConstantRows {
public:
    using value_type = std::array<float, 4>;
    ConstantRows() = default;
    ConstantRows(const value_type* rows, size_t count) : rows_(rows), count_(count) {}
    const value_type* data() const { return rows_; }
    size_t size() const { return count_; }
    bool empty() const { return count_ == 0; }
    const value_type& front() const { return rows_[0]; }
    const value_type& operator[](size_t i) const { return rows_[i]; }
    const value_type* begin() const { return rows_; }
    const value_type* end() const { return rows_ + count_; }

private:
    const value_type* rows_ = nullptr;
    size_t count_ = 0;
};

namespace detail {
template <size_t Rows>
struct PooledVertexDrawData;   // vertex_draw_pool.cpp: a pool slot's object and rows
}  // namespace detail

class VertexDrawData {
public:
    // Whether create* accepts a draw on a target of these dimensions: finite and positive. A producer that must decide
    // a refusal before it makes the draw (xd3d8's front, spec M18-D4.1) asks here.
    static bool valid_target(float width, float height, float depth_scale);
    // attributes_bounded: the caller checked the draw's vertex bytes with
    // vertex_attributes_bounded. Only then, and when every bound constant
    // passes the same check here, does lowering() select the bounded program.
    //
    // constant_generation (M17-D6): the producer's counter for the whole constant register file, bumped only when a
    // write changed bytes (xd3d8 StateBlock::vs_constant_generation). Two draws from one producer with equal
    // generations have byte-equal constants, so a renderer may reuse a constant block it already wrote. A producer
    // with no such counter leaves it 0, which a renderer must not take as proof of anything.
    static std::shared_ptr<const VertexDrawData> create(std::shared_ptr<const VertexProgramSnapshot>,
        const float (&constants)[192][4], float width, float height, float depth_scale, std::string& reason,
        bool attributes_bounded = false, uint64_t constant_generation = 0);
    static std::shared_ptr<const VertexDrawData> create(std::shared_ptr<const VertexProgramSnapshot>,
        const VertexConstantRegisters&, float width, float height, float depth_scale, std::string& reason,
        bool attributes_bounded = false, uint64_t constant_generation = 0);
    // The bounded-program decision made by the consumer instead of the producer (M17 notes, "Fast attribute scan"). The
    // proof that selects the bounded program reads every bound constant row and every float lane of the draw's vertex
    // bytes. Done by the producer (the game's thread) it cost the Vita 2 to 6 ms per heavy-scene frame, which the
    // heavy scene (bound by that thread) lost; the consumer (the render thread) has the time. A deferred draw
    // is created with its constants owned and its lowering undecided; the consumer calls resolve_lowering() with the
    // draw's own vertex bytes (the frame arena range DrawCall::vertices, which holds exactly the vertices it draws,
    // `layout.stride` bytes apart) before it asks for a program. The decision is the one create(..., true) makes for
    // those bytes: bounded exactly when every bound constant and every float lane passes xshader::vertex_value_bounded.
    // A snapshot with no bounded program is decided at once (strict), so a build without the option never defers.
    // lowering() on a deferred draw nobody has resolved is the strict lowering, which is exact for every binding.
    static std::shared_ptr<const VertexDrawData> create_deferred(std::shared_ptr<const VertexProgramSnapshot>,
        const float (&constants)[192][4], float width, float height, float depth_scale, std::string& reason,
        uint64_t constant_generation = 0);
    static std::shared_ptr<const VertexDrawData> create_deferred(std::shared_ptr<const VertexProgramSnapshot>,
        const VertexConstantRegisters&, float width, float height, float depth_scale, std::string& reason,
        uint64_t constant_generation = 0);
    // Decides (once; later calls return the decision) and returns the lowering for the draw whose vertices are
    // vertices[0, vertex_count). Safe to call from any one consumer thread at a time; racing consumers would compute
    // and store the same decision.
    const xshader::VertexGlsl& resolve_lowering(const uint8_t* vertices, size_t vertex_count,
                                                const VertexLayout& layout) const;
    // The same decision for a consumer that has proved the vertex bytes itself: `vertices_bounded` is
    // VertexBoundsScan(layout).bounded over exactly the vertices resolve_lowering would scan (the gxm renderer takes it
    // from VertexBoundsScan::copy_bounded while it copies the draw's run into its frame slot, so the bytes are read once).
    // The bound constants are still checked here. Decides once: a draw already decided returns its decision and
    // ignores the verdict, as resolve_lowering ignores the bytes.
    const xshader::VertexGlsl& resolve_lowering_proved(bool vertices_bounded) const;
    // True while a deferred draw's lowering is undecided, so its next resolve_lowering call decides it.
    bool lowering_pending() const { return lowering_.load(std::memory_order_acquire) == nullptr; }
    const VertexProgramSnapshot& shader() const { return *shader_; }
    const std::shared_ptr<const VertexProgramSnapshot>& shader_snapshot() const { return shader_; }
    ConstantRows constants() const { return ConstantRows(rows_, row_count_); }
    // The lowering this draw's GPU program uses: the snapshot's bounded one
    // when the bindings qualified (at creation, or at resolve_lowering() for a
    // deferred draw), otherwise lowered().
    const xshader::VertexGlsl& lowering() const {
        const auto* decided = lowering_.load(std::memory_order_acquire);
        return decided ? *decided : shader_->lowered();
    }
    // Explicit CPU-reference diagnostic. GPU recording and execution never
    // classify constant values; snapshots retain their exact bound bits.
    bool constants_supported() const;
    float width() const { return width_; }
    float height() const { return height_; }
    float depth_scale() const { return depth_scale_; }
    uint64_t constant_generation() const { return constant_generation_; }
private:
    template <size_t Rows>
    friend struct detail::PooledVertexDrawData;
    VertexDrawData(std::shared_ptr<const VertexProgramSnapshot>, std::vector<std::array<float, 4>>,
                   float width, float height, float depth_scale, const xshader::VertexGlsl* lowering,
                   uint64_t constant_generation);
    // A draw whose `row_count` rows live at `rows`, storage that outlives it (a pool slot); filled by the caller.
    VertexDrawData(std::shared_ptr<const VertexProgramSnapshot>, const std::array<float, 4>* rows, size_t row_count,
                   float width, float height, float depth_scale, const xshader::VertexGlsl* lowering,
                   uint64_t constant_generation);
    // Stores and returns the decision of a deferred draw: the bounded program when `bounded`, otherwise the strict one.
    const xshader::VertexGlsl& decide_lowering(bool bounded) const;
    // Records whether every bound constant row passes the bounded program's magnitude bound, once the rows are in place
    // (the constructor for owned rows, the pool slot after it copies its rows): the maker's thread (xd3d8's recorder)
    // checks them, so the consumer (the render thread, the Vita's busier one) only reads rows_bounded_. The rows never
    // change after the draw is made.
    void note_rows();
    // The same with the largest lane word gather_constant_rows returned for the rows (already in place).
    void note_rows(uint32_t largest_magnitude);
    // attributes_bounded is ignored when `deferred`.
    static std::shared_ptr<const VertexDrawData> create_owned(std::shared_ptr<const VertexProgramSnapshot>,
        const float (&constants)[192][4],
        float width, float height, float depth_scale, std::string& reason, bool attributes_bounded, bool deferred,
        uint64_t constant_generation);
    std::shared_ptr<const VertexProgramSnapshot> shader_;
    // Owned by shader_. Null only for a deferred draw that resolve_lowering() has not decided yet.
    mutable std::atomic<const xshader::VertexGlsl*> lowering_;
    // Only the shader's static bindings, in their order: owned_rows_ for a draw made with the heap, a pool slot's rows
    // otherwise; rows_ points at whichever holds them (the object never moves: its atomic forbids it).
    std::vector<std::array<float, 4>> owned_rows_;
    const std::array<float, 4>* rows_ = nullptr;
    size_t row_count_ = 0;
    bool rows_bounded_ = false;   // note_rows
    float width_, height_, depth_scale_;
    uint64_t constant_generation_;
};
} // namespace rhi
