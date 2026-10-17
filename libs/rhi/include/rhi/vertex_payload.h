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
};

class VertexDrawData {
public:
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
    const std::vector<std::array<float, 4>>& constants() const { return constants_; }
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
    VertexDrawData(std::shared_ptr<const VertexProgramSnapshot>, std::vector<std::array<float, 4>>,
                   float width, float height, float depth_scale, const xshader::VertexGlsl* lowering,
                   uint64_t constant_generation);
    // Stores and returns the decision of a deferred draw: the bounded program when `bounded`, otherwise the strict one.
    const xshader::VertexGlsl& decide_lowering(bool bounded) const;
    // attributes_bounded is ignored when `deferred`.
    static std::shared_ptr<const VertexDrawData> create_owned(std::shared_ptr<const VertexProgramSnapshot>,
        const float (&constants)[192][4],
        float width, float height, float depth_scale, std::string& reason, bool attributes_bounded, bool deferred,
        uint64_t constant_generation);
    std::shared_ptr<const VertexProgramSnapshot> shader_;
    // Owned by shader_. Null only for a deferred draw that resolve_lowering() has not decided yet.
    mutable std::atomic<const xshader::VertexGlsl*> lowering_;
    std::vector<std::array<float, 4>> constants_; // only the shader's static bindings, in their order
    float width_, height_, depth_scale_;
    uint64_t constant_generation_;
};
} // namespace rhi
