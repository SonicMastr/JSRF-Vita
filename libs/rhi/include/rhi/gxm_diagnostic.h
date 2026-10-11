#pragma once
#include <rhi/rhi.h>
#include <rhi/gxm_vertex_bank.h>

namespace rhi {
enum class GxmStreamPool { UncachedMain, Cdram };
struct GxmTextureStatistics {
    uint64_t uploaded_bytes = 0, initialized_bytes = 0, copied_images = 0, fragment_waits = 0;
    uint32_t resident_bytes = 0;
    size_t resident_images = 0;
};
struct GxmVertexStatistics {
    uint64_t gpu_draws = 0, cpu_draws = 0, bank_misses = 0, numeric_rejections = 0, budget_rejections = 0;
    unsigned programs = 0;
};
// Native-GXM bring-up only: 640x480 clip-position/diffuse, owned NV2A vertices
// from a static offline bank, and stage-zero level-zero RGBA8 textures.
// An empty bank uses owned CPU vertex fallback. The back buffer is presented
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
};
std::unique_ptr<GxmDiagnosticBackend> create_gxm_diagnostic_backend(
    GxmStreamPool pool, const GpuOptions& options, std::string& err,
    GxmVertexBank vertices = compiled_gxm_vertex_bank());
} // namespace rhi
