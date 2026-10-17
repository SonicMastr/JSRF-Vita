#include "collect_keys.h"

#include <memory>
#include <system_error>

#include <rhi/rhi.h>

#include "fixture_suite.h"
#include "smoke_renderer.h"

namespace gxm_smoke {
namespace {

// The null backend validates a frame and keeps the texture bookkeeping a renderer does (the same frames the device runs
// must be accepted, and the frame that must be refused, resource_checks.cpp's invalid batch, must be refused); the
// collector then observes it. The same pair as host_common's create_gxm_identity_backend, with the collector in reach so
// that the caller can read its counts.
class CollectingBackend final : public rhi::Backend {
public:
    CollectingBackend(const std::filesystem::path& folder, uint32_t fast_vertex_lowering)
        : null_(rhi::create_null_backend()),
          collector_(folder, fast_vertex_lowering, host::CompatStates::NormalOnly) {}

    bool execute(const rhi::FrameList& frame, std::string& err) override {
        if (!null_->execute(frame, err)) return false;
        return collector_.observe(frame, err);
    }
    const char* name() const override { return "null-gxm-smoke-collector"; }
    const host::GxmIdentityCounts& counts() const { return collector_.counts(); }

private:
    std::unique_ptr<rhi::NullBackend> null_;
    host::GxmIdentityCollector collector_;
};

}  // namespace

bool collect_fixture_keys(const std::filesystem::path& folder, uint32_t fast_vertex_lowering,
                          host::GxmIdentityCounts& counts, std::string& err) {
    std::error_code ec;
    if (!std::filesystem::is_directory(folder, ec)) {
        err = "the identity folder does not exist: " + folder.string();
        return false;
    }
    if (host::path_is_inside_repository(folder)) {
        err = "the identity folder is inside the repository; keep it outside (AGENTS rule 3): " + folder.string();
        return false;
    }
    // The renderer owns the backend in the device app; here SmokeRenderer holds it, so keep a pointer for the counts.
    auto backend = std::make_unique<CollectingBackend>(folder, fast_vertex_lowering);
    const CollectingBackend* observed = backend.get();
    SmokeRenderer renderer(std::move(backend), SmokeRenderer::Mode::Collect);
    const bool ok = run_fixture_suite(renderer, err);
    counts = observed->counts();
    return ok;
}

}  // namespace gxm_smoke
