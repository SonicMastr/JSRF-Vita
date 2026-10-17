#pragma once
// The renderer under test in the GXM device fixtures (spec M17-D15.3; plan Task 31): the product's gxm renderer, made by
// rhi::create_gxm_renderer, behind the small interface the checks use. Reading a pixel is the renderer's own test-only
// read-back, Backend::read_color_image(0): a 2D-engine copy of the 640x480 back buffer into the probe buffer, waited on, so a
// fixture sees what the GPU really drew. The renderer must be created with a probe frame listed (the probe buffer exists
// then; the frame is never reached).
//
// Not a diagnostic: the checks that depended on the old diagnostic backend's contracts (texture and vertex statistics,
// the poisoning of completed geometry, the display read-back, its fragment-program budget) are gone; what they
// guarded is the product's own rules now (the frame slots, M17-D5; the bank, M17-D10) and is tested on the desktop
// against the libgxm shim (tests/cmake/vita_gxm/).
#include <rhi/gxm_renderer.h>
#include <rhi/rhi.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

class SmokeRenderer {
public:
    explicit SmokeRenderer(std::unique_ptr<rhi::Backend> backend) : backend_(std::move(backend)) {}

    // Runs the frame. The image cached for read_pixel is dropped.
    bool execute(const rhi::FrameList& frame, std::string& err) {
        cached_ = false;
        return backend_->execute(frame, err);
    }
    // The back buffer's pixel (x, y), rows top first as D3D numbers them. The whole image is read once per executed frame.
    bool read_pixel(uint32_t x, uint32_t y, uint8_t (&rgba)[4], std::string& err) {
        if (!cached_) {
            if (!backend_->read_color_image(0, image_, err)) return false;
            cached_ = true;
        }
        if (x >= image_.width || y >= image_.height) {
            err = "GXM smoke: pixel outside the back buffer";
            return false;
        }
        const uint8_t* source = image_.rgba.data() + (size_t(y) * image_.width + x) * 4;
        for (unsigned c = 0; c < 4; ++c) rgba[c] = source[c];
        return true;
    }
    // A colour target's pixel, for the checks that draw to a target.
    bool read_target_pixel(rhi::TextureId target, uint32_t x, uint32_t y, uint8_t (&rgba)[4], std::string& err) {
        rhi::ColorImage image;
        if (!backend_->read_color_image(target, image, err)) return false;
        if (x >= image.width || y >= image.height) {
            err = "GXM smoke: pixel outside the target";
            return false;
        }
        const uint8_t* source = image.rgba.data() + (size_t(y) * image.width + x) * 4;
        for (unsigned c = 0; c < 4; ++c) rgba[c] = source[c];
        return true;
    }
    void report_statistics() { backend_->report_statistics(); }

private:
    std::unique_ptr<rhi::Backend> backend_;
    rhi::ColorImage image_;
    bool cached_ = false;
};
