#pragma once
// M16-D3: immutable host-owned program/constant snapshots. Vertex bytes stay
// in DrawCall::vertices, copied into the owning frame arena before enqueue.
#include <array>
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
    // The two-step form, for a producer that proves the attributes on bytes it has not copied yet (xd3d8: the arena
    // copy of the draw, scanned while it is still in the CPU cache). begin() does everything that can refuse the draw
    // and the cheap constant check; the producer then copies its vertices, runs a VertexBoundsScan over the copy only
    // when needs_attribute_proof() says the bounded program is still possible, and finishes with the verdict. A
    // refused draw (an empty Pending) has copied nothing. finish() with a verdict of true selects the bounded program
    // only if needs_attribute_proof() was true.
    class Pending {
    public:
        explicit operator bool() const { return bool(data_); }
        // True when the snapshot has a bounded program and every bound constant passed: only then does the attribute
        // verdict matter.
        bool needs_attribute_proof() const { return needs_proof_; }
        std::shared_ptr<const VertexDrawData> finish(bool attributes_bounded) &&;
    private:
        friend class VertexDrawData;
        std::shared_ptr<VertexDrawData> data_;
        bool needs_proof_ = false;
    };
    static Pending begin(std::shared_ptr<const VertexProgramSnapshot>, const float (&constants)[192][4],
        float width, float height, float depth_scale, std::string& reason, uint64_t constant_generation = 0);
    static Pending begin(std::shared_ptr<const VertexProgramSnapshot>, const VertexConstantRegisters&,
        float width, float height, float depth_scale, std::string& reason, uint64_t constant_generation = 0);
    const VertexProgramSnapshot& shader() const { return *shader_; }
    const std::shared_ptr<const VertexProgramSnapshot>& shader_snapshot() const { return shader_; }
    const std::vector<std::array<float, 4>>& constants() const { return constants_; }
    // The lowering this draw's GPU program uses: the snapshot's bounded one
    // when the bindings qualified at creation, otherwise lowered().
    const xshader::VertexGlsl& lowering() const { return *lowering_; }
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
    static std::shared_ptr<const VertexDrawData> create_owned(std::shared_ptr<const VertexProgramSnapshot>,
        const float (&constants)[192][4],
        float width, float height, float depth_scale, std::string& reason, bool attributes_bounded,
        uint64_t constant_generation);
    std::shared_ptr<const VertexProgramSnapshot> shader_;
    const xshader::VertexGlsl* lowering_; // owned by shader_
    std::vector<std::array<float, 4>> constants_; // only the shader's static bindings, in their order
    float width_, height_, depth_scale_;
    uint64_t constant_generation_;
};
} // namespace rhi
