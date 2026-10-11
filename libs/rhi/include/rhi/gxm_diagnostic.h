#pragma once
#include <rhi/rhi.h>
#include <rhi/gxm_vertex_bank.h>
#include <rhi/gxm_combiner_bank.h>

namespace rhi {
enum class GxmStreamPool { UncachedMain, Cdram };
struct GxmTextureBudget {
    // M16-D8: immutable planner/backing budget. Larger qualification candidates
    // do not establish the real native host's main-RAM or shader budget.
    uint32_t bytes = 4u << 20;
    uint32_t images = 128;
};
struct GxmTextureStatistics {
    uint64_t uploaded_bytes = 0, initialized_bytes = 0, copied_images = 0, fragment_waits = 0;
    uint32_t resident_bytes = 0;
    size_t resident_images = 0;
    uint64_t preserved_bytes = 0;
};
struct GxmCombinerStatistics {
    uint64_t specialized_draws=0,generic_draws=0,bank_misses=0,budget_rejections=0;
};
struct GxmVertexStatistics {
    uint64_t gpu_draws = 0, cpu_draws = 0, bank_misses = 0, numeric_rejections = 0, budget_rejections = 0;
    unsigned programs = 0;
    uint64_t fixed_gpu_draws = 0;
    unsigned registered_sources = 0;
};
// Native-GXM bring-up only: 640x480 clip-position/diffuse, GPU fixed-function
// transforms/lighting/texgen from compact inputs, owned NV2A vertices
// from a static offline bank, and four sampled texture stages.
// Empty banks use owned CPU vertices and the generic GPU combiner. Supplied
// bank entries and their GXP bytes must remain immutable for backend lifetime.
// The back buffer is presented
// through a GPU texture pass to a centered 4:3 region on the Vita display.
// Unsupported frames fail before submission. No host renderer option is
// exposed until texture, state, target, NV2A and display coverage qualifies.
class GxmDiagnosticBackend : public Backend {
public:
    virtual bool read_pixel(uint32_t x, uint32_t y, uint8_t (&rgba)[4], std::string& err) = 0;
    virtual bool read_display_pixel(uint32_t x, uint32_t y, uint8_t (&rgba)[4], std::string& err) = 0;
    // Deliberately overwrite completed geometry to exercise ownership on the
    // device. Does not wait for fragment completion or use a global finish.
    virtual bool poison_completed_geometry(std::string& err) = 0;
    virtual GxmTextureStatistics texture_statistics() const = 0;
    virtual GxmVertexStatistics vertex_statistics() const = 0;
    virtual GxmCombinerStatistics combiner_statistics() const = 0;
};
std::unique_ptr<GxmDiagnosticBackend> create_gxm_diagnostic_backend(
    GxmStreamPool pool, const GpuOptions& options, std::string& err,
    GxmVertexBank vertices = compiled_gxm_vertex_bank(),
    GxmCombinerBank combiners = compiled_gxm_combiner_bank(),
    GxmTextureBudget textures = {});
} // namespace rhi
