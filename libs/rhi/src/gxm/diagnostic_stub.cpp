#include <rhi/gxm_diagnostic.h>

namespace rhi {
std::unique_ptr<GxmDiagnosticBackend> create_gxm_diagnostic_backend(
    GxmStreamPool, const GpuOptions&, std::string& err, GxmVertexBank, GxmCombinerBank) {
    err = "GXM diagnostic requires Vita and offline GXP shaders (JSRF_GXM_SHADER_DIR)";
    return nullptr;
}
} // namespace rhi
