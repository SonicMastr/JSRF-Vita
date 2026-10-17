#pragma once
// M16-D3: immutable host-owned program/constant snapshots. Vertex bytes stay
// in DrawCall::vertices, copied into the owning frame arena before enqueue.
#include <array>
#include <memory>
#include <xshader/glsl_vertex.h>
#include <xshader/batch.h>
#include <xshader/native_vertex.h>
#include "rhi/vertex_constants.h"

namespace rhi {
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
    const xshader::VertexGlsl& lowered() const { return lowered_; }
    const xshader::PreparedProgram& prepared() const { return prepared_; }
    xshader::NativeVertexKernel native_kernel() const { return native_kernel_; }
    // Explicit reference diagnostic only. GPU execution never calls this
    // interval proof, including while creating a shader snapshot.
    bool binding_bounds_sufficient() const;
private:
    VertexProgramSnapshot(xshader::Program program, xshader::VertexGlsl lowered, xshader::NativeVertexKernel kernel,
                          std::vector<uint32_t> microcode = {});
    xshader::Program program_;
    xshader::VertexGlsl lowered_;
    xshader::PreparedProgram prepared_;
    // Caller supplies only a static kernel verified by full microcode equality
    // (M16-D6); no guest pointer or shader-handle lifetime reaches the renderer.
    xshader::NativeVertexKernel native_kernel_ = nullptr;
    std::vector<uint32_t> microcode_;
    std::vector<uint8_t> used_inputs_; // all referenced v registers, including undeclared zero inputs
};

class VertexDrawData {
public:
    static std::shared_ptr<const VertexDrawData> create(std::shared_ptr<const VertexProgramSnapshot>,
        const float (&constants)[192][4], float width, float height, float depth_scale, std::string& reason);
    static std::shared_ptr<const VertexDrawData> create(std::shared_ptr<const VertexProgramSnapshot>,
        const VertexConstantRegisters&, float width, float height, float depth_scale, std::string& reason);
    const VertexProgramSnapshot& shader() const { return *shader_; }
    const std::shared_ptr<const VertexProgramSnapshot>& shader_snapshot() const { return shader_; }
    const std::vector<std::array<float, 4>>& constants() const { return constants_; }
    // Explicit CPU-reference diagnostic. GPU recording and execution never
    // classify constant values; snapshots retain their exact bound bits.
    bool constants_supported() const;
    float width() const { return width_; }
    float height() const { return height_; }
    float depth_scale() const { return depth_scale_; }
private:
    VertexDrawData(std::shared_ptr<const VertexProgramSnapshot>, std::vector<std::array<float, 4>>,
                   float width, float height, float depth_scale);
    static std::shared_ptr<const VertexDrawData> create_owned(std::shared_ptr<const VertexProgramSnapshot>,
        const float (&constants)[192][4],
        float width, float height, float depth_scale, std::string& reason);
    std::shared_ptr<const VertexProgramSnapshot> shader_;
    std::vector<std::array<float, 4>> constants_; // only the shader's static bindings, in their order
    float width_, height_, depth_scale_;
};
} // namespace rhi
