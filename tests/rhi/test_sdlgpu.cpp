// The SDL GPU backend (spec M3a-D3) on a real, hidden window. A machine without Direct3D 12 or Vulkan cannot create
// the device (risk M3a-R3); the test then reports why and skips instead of failing.
#include <doctest/doctest.h>
#include <rhi/rhi.h>
#include <xplat/xplat.h>

#include <string>

TEST_CASE("the SDL GPU backend clears and presents frames to a window") {
    xplat_window* window = xplat_window_create("jsrf sdlgpu test", 64, 64, 1);
    REQUIRE_MESSAGE(window, xplat_last_error());
    std::string err;
    std::unique_ptr<rhi::Backend> backend = rhi::create_sdlgpu_backend(window, err);
    if (!backend) {
        MESSAGE("SDL GPU unavailable, skipping: " << err);
        xplat_window_destroy(window);
        return;
    }
    const std::string driver = backend->name();
    CHECK((driver == "direct3d12" || driver == "vulkan" || driver == "metal"));
    for (uint64_t n = 1; n <= 3; ++n) {
        rhi::FrameList f;
        f.begin_frame(n);
        rhi::ClearOp clear;
        clear.color = true;
        clear.rgba[1] = 0.25f * float(n);
        f.begin_pass(rhi::Target::Backbuffer, clear);
        f.end_pass();
        f.present();
        CHECK_MESSAGE(backend->execute(f, err), err);
    }
    rhi::FrameList bad;
    bad.present();
    CHECK_FALSE(backend->execute(bad, err));   // validation runs before the GPU sees anything
    CHECK(err == "a frame must start with BeginFrame");
    backend.reset();
    xplat_window_destroy(window);
}
