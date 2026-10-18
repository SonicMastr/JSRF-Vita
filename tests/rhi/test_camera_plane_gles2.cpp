// The GXM device fixtures' camera-plane family (apps/gxm_smoke/camera_plane_checks.h; spec M17-D4, amended 2026-10-18)
// on the desktop's OpenGL ES 2.0 backend, which clips in homogeneous space as the NV2A does. Two things are checked:
// the family's reference (the floor clipped against the near plane, the culled windings) is what a real GPU draws, so
// a device failure is the device's; and in the thin wedges where the clipped floor and libgxm's clamped placement
// disagree, a clipping GPU draws every pixel as the clipped floor says, so the device's wedge counts measure which
// placement the SGX follows.
#include <doctest/doctest.h>
#include <rhi/rhi.h>

#include <regex>
#include <string>
#include <vector>

#include "camera_plane_checks.h"
#include "rhi_test_helpers.h"
#include "smoke_log.h"
#include "smoke_renderer.h"

namespace {

std::vector<std::string>& captured() {
    static std::vector<std::string> lines;
    return lines;
}
void capture(const char* line) { captured().push_back(line); }

}  // namespace

TEST_CASE("the camera-plane fixtures pass on the desktop GLES2, which draws the wedges as the clipped floor") {
    rhi::GpuOptions options;
    options.experimental_gpu_vertices = true;   // the family's NV2A draws run on the GPU, as on the Vita
    rhi_test::Gles2Session session(options);
    if (!session.available()) return;
    captured().clear();
    set_smoke_log_sink(&capture);
    {
        SmokeRenderer renderer(session.take_backend(), SmokeRenderer::Mode::Device);
        unsigned frames = 0;
        std::string err;
        const bool passed = camera_plane_checks(renderer, frames, err);
        CHECK_MESSAGE(passed, err);
        CHECK(frames == 38);   // the target's create and destroy, and 2 floors x 3 paths x 3 cull modes x 2 targets
    }
    set_smoke_log_sink(nullptr);
    // One wedge line per floor: the straight floor has no wedge (its long edges run through the screen centre, where
    // both placements put them); the turned floor's wedge pixels are all drawn as clipped.
    unsigned wedge_lines = 0;
    const std::regex wedge_line("GXM camera plane: floor turned ([0-9]+) degrees: ([0-9]+) pixels where clipping and "
                                "the clamp's placement disagree; drawn as clipped ([0-9]+), as the clamp places it "
                                "([0-9]+)\n?");
    for (const std::string& line : captured()) {
        std::smatch m;
        if (!std::regex_match(line, m, wedge_line)) continue;
        const int degrees = std::stoi(m[1].str());
        const unsigned long wedge = std::stoul(m[2].str()), as_clipped = std::stoul(m[3].str()),
                            as_clamped = std::stoul(m[4].str());
        ++wedge_lines;
        INFO(line);
        if (degrees == 0) CHECK(wedge == 0);
        if (degrees == 30) {
            CHECK(wedge > 1000);   // the 12 frames that draw the turned floor, a few hundred sampled pixels each
            CHECK(as_clipped == wedge);
            CHECK(as_clamped == 0);
        }
    }
    CHECK(wedge_lines == 2);
}
