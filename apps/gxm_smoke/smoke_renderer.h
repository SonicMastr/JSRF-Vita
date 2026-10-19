#pragma once
// The renderer under test in the GXM device fixtures (spec M17-D15.3; plan Task 31), behind the small interface the checks
// use. It has two modes:
//
//   Device   the product's gxm renderer (rhi::create_gxm_renderer, made by main.cpp). Reading a pixel is the renderer's
//            own test-only read-back, Backend::read_color_image(0): a 2D-engine copy of the 640x480 back buffer into the
//            probe buffer, waited on, so a fixture sees what the GPU really drew. The renderer must be created with a
//            probe frame listed (the probe buffer exists then; the frame is never reached).
//   Collect  any rhi::Backend that only observes frames (collect_main.cpp: the null backend around the bank key
//            collector, spec M17-D10). Nothing is drawn, so a read returns zeros and compares() is false: every check
//            skips its comparison and goes on, and the run submits exactly the frames the device run submits. A check
//            that compares pixels asks compares() right after it reads them.
//
// Frame arenas (spec M17-D5a). Given the blocks the renderer mapped (GpuOptions::frame_arenas: on the device, main.cpp's
// three 8 MiB uncached memblocks, as the Vita host allocates them), execute() runs each frame from a recording on one of
// them, as the game's frames are run: the renderer draws the vertex and index runs in place, and the recording is
// overwritten only after its arena fence passed (frame_arenas.h). Without blocks (the collector) a frame runs as the
// check built it. execute_from_heap() always runs it as built, so the renderer copies its runs into the frame slots.
//
// Not a diagnostic: the checks that depended on the old diagnostic backend's contracts (texture and vertex statistics,
// the poisoning of completed geometry, the display read-back, its fragment-program budget) are gone; what they
// guarded is the product's own rules now (the frame slots, M17-D5; the bank, M17-D10) and is tested on the desktop
// against the libgxm shim (tests/cmake/vita_gxm/).
#include <rhi/rhi.h>

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "frame_arenas.h"

class SmokeRenderer {
public:
    enum class Mode { Device, Collect };

    // `frame_arenas`: the blocks the renderer mapped, which must outlive this object; empty to run frames as built.
    explicit SmokeRenderer(std::unique_ptr<rhi::Backend> backend, Mode mode = Mode::Device,
                           const std::vector<rhi::ArenaBlock>& frame_arenas = {})
        : backend_(std::move(backend)), mode_(mode), arenas_(frame_arenas) {}

    // True when pixels are really read, so a check compares them with its reference. False when collecting.
    bool compares() const { return mode_ == Mode::Device; }

    // Runs the frame: from a recording on a frame arena when there are any, else as built. The image cached for
    // read_pixel is dropped.
    bool execute(const rhi::FrameList& frame, std::string& err) {
        if (arenas_.empty()) return execute_from_heap(frame, err);
        cached_ = false;
        return arenas_.execute(*backend_, frame, err);
    }
    // Runs the frame as built, its arena on the heap: the gxm renderer copies its runs into the frame slots (M17-D5),
    // as it does for a game frame that outgrew its arena. The image cached for read_pixel is dropped.
    bool execute_from_heap(const rhi::FrameList& frame, std::string& err) {
        cached_ = false;
        return backend_->execute(frame, err);
    }
    // The back buffer's pixel (x, y), rows top first as D3D numbers them. The whole image is read once per executed frame.
    bool read_pixel(uint32_t x, uint32_t y, uint8_t (&rgba)[4], std::string& err) {
        if (mode_ == Mode::Collect) return zero_pixel(x, y, rgba, err);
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
        if (mode_ == Mode::Collect) return zero_pixel(x, y, rgba, err);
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
    // A whole image at once, for a check that reads many pixels: the back buffer (target 0) or a colour target, rows top
    // first, RGBA. Collecting, it is a black 640x480 image with alpha 0 (nothing was drawn).
    bool read_image(rhi::TextureId target, rhi::ColorImage& image, std::string& err) {
        if (mode_ == Mode::Collect) {
            image.width = 640;
            image.height = 480;
            image.rgba.assign(size_t(640) * 480 * 4, 0);
            return true;
        }
        return backend_->read_color_image(target, image, err);
    }
    void report_statistics() { backend_->report_statistics(); }

private:
    // The fixtures keep to 640x480 (M17-D15.3), so a collecting run still catches a read outside the image.
    static bool zero_pixel(uint32_t x, uint32_t y, uint8_t (&rgba)[4], std::string& err) {
        if (x >= 640 || y >= 480) {
            err = "GXM smoke: pixel outside the 640x480 image";
            return false;
        }
        for (unsigned c = 0; c < 4; ++c) rgba[c] = 0;
        return true;
    }

    std::unique_ptr<rhi::Backend> backend_;
    Mode mode_;
    gxm_smoke::ArenaRecordings arenas_;
    rhi::ColorImage image_;
    bool cached_ = false;
};
