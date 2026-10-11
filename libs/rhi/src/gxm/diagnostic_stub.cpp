#include <rhi/gxm_diagnostic.h>
#include "texture_heap.h"

namespace rhi {
std::unique_ptr<GxmDiagnosticBackend> create_gxm_diagnostic_backend(
    GxmStreamPool, const GpuOptions&, std::string& err, GxmVertexBank, GxmCombinerBank, GxmTextureBudget textures) {
    err=gxm::texture_budget_error(textures);
    if (!err.empty()) return nullptr;
    err = "GXM diagnostic requires Vita and offline GXP shaders (JSRF_GXM_SHADER_DIR)";
    return nullptr;
}
} // namespace rhi
