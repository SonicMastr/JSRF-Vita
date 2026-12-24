// The half of the device that records: what the device layer's half (gpu_gxm.h) asks of it once the objects are made,
// their memory allocated and their data staged. It builds each draw's DrawInfo (the stand-in textures, the rows its
// program reads, what the decisions read), records it (encode.h) and has the decisions made (decider.h).
//
// Two ways to reach it, chosen at start (JET2_GXM_ENCODE, read once):
//   inline   Backend, on the device layer's thread: each call records at once.
//   thread   PacketWriter (packets.h) on the device layer's thread writes each call into a ring as a small packet, and
//            the encode thread plays the packets into a Backend, in the order of the calls.
// Either way the render thread gets the same records.
#pragma once

#include <cstdint>
#include <vector>

#include "constant_plan.h"
#include "bank.h"
#include "encode.h"
#include "gpu.h"
#include "objects.h"
#include "run_pass.h"
#include "scale_masks.h"

namespace jet2::gxm {

// What a scan found, for the objects the draws' decisions and rows read (gpu_gxm.cpp publish): applied, then deleted,
// by the recording half, between the draws as the calls ran.
struct ScanResult {
    virtual ~ScanResult() = default;
    virtual void apply() = 0;
};

class Calls {
public:
    virtual ~Calls() = default;

    virtual void draw(const gpu::Draw& d) = 0;   // with a vertex and a pixel shader
    // The creations' records. `staged`: the block of stage_texture or stage_geometry (encode.h), the render thread's.
    virtual void texture(gpu::Texture* texture, const gpu::TextureDesc& desc, void* staged) = 0;
    virtual void geometry(gpu::Geometry* geometry, void* staged, UINT stride, UINT vertex_count, UINT index_count) = 0;
    virtual void shader(gpu::Shader* shader, gpu::Stage stage, uint16_t attributes) = 0;
    virtual void release(gpu::Texture* texture) = 0;
    virtual void release(gpu::Geometry* geometry) = 0;
    virtual void texture_scanned(gpu::Texture* texture, const TextureFacts& facts) = 0;
    virtual void scanned(ScanResult* result) = 0;   // owned from here on
    virtual void clear_colour(gpu::Texture* target, const float rgba[4], const RECT* rects, UINT count) = 0;
    virtual void clear_depth(gpu::Texture* target, bool depth, bool stencil, float z, uint8_t s) = 0;
    virtual void copy(gpu::Texture* to, gpu::Texture* from) = 0;
    virtual bool read(gpu::Texture* texture, std::vector<uint8_t>& pixels, UINT& width, UINT& height) = 0;   // waits
    virtual void end_frame(gpu::Texture* back, UINT width, UINT height, uint32_t cells_meshes,
                           uint32_t cells_bytes) = 0;
    // Ends the frame; waits while the render thread is still on the frame before.
    virtual void present() = 0;
    virtual void set_vsync(bool on) = 0;
    // The render thread is woken for everything given so far, without waiting for it.
    virtual void flush() = 0;
    // Waits until the recording half has done everything given: its counters can be read, and nothing of it runs.
    virtual void settle() {}
    virtual void drain() = 0;   // and until the render thread has played it
    virtual void shutdown() = 0;   // the last call: the sink shuts down
};

// What the backend reads besides the calls' own, all made before the first draw.
struct BackendSetup {
    Recorder& recorder;
    const Bank& bank;
    gpu::Texture* const& white_2d;   // what a sampled unit gets when the game bound nothing the program can sample
    gpu::Texture* const& white_cube;
    const gpu::Sampler* stand_in_sampler;
    RowsMode rows_mode;                          // JET2_GXM_ROWS
    const std::vector<uint32_t>& checked_frames;   // of kCheck: JET2_SHOT_FRAMES
    RunPass& runs;                               // JET2_GXM_RUNS (run_pass.h)
};

class Backend final : public Calls {
public:
    explicit Backend(const BackendSetup& setup) : setup_(setup) {}

    void draw(const gpu::Draw& d) override;
    void texture(gpu::Texture* texture, const gpu::TextureDesc& desc, void* staged) override {
        setup_.recorder.record_texture(texture, desc, staged);
    }
    void geometry(gpu::Geometry* geometry, void* staged, UINT stride, UINT vertex_count, UINT index_count) override {
        setup_.recorder.record_geometry(geometry, staged, stride, vertex_count, index_count);
    }
    void shader(gpu::Shader* shader, gpu::Stage stage, uint16_t attributes) override {
        setup_.recorder.create_shader(shader, stage, attributes);
    }
    void release(gpu::Texture* texture) override { setup_.recorder.release_texture(texture); }
    void release(gpu::Geometry* geometry) override {
        setup_.runs.drop(*geometry);
        setup_.recorder.release_geometry(geometry);
    }
    void texture_scanned(gpu::Texture* texture, const TextureFacts& facts) override {
        setup_.recorder.texture_scanned(texture, facts);
    }
    void scanned(ScanResult* result) override {
        result->apply();
        delete result;
    }
    void clear_colour(gpu::Texture* target, const float rgba[4], const RECT* rects, UINT count) override {
        setup_.recorder.clear_colour(target, rgba, rects, count);
    }
    void clear_depth(gpu::Texture* target, bool depth, bool stencil, float z, uint8_t s) override {
        setup_.recorder.clear_depth(target, depth, stencil, z, s);
    }
    void copy(gpu::Texture* to, gpu::Texture* from) override { setup_.recorder.copy(to, from); }
    bool read(gpu::Texture* texture, std::vector<uint8_t>& pixels, UINT& width, UINT& height) override {
        return setup_.recorder.read(texture, pixels, width, height);
    }
    void end_frame(gpu::Texture* back, UINT width, UINT height, uint32_t cells_meshes,
                   uint32_t cells_bytes) override {
        setup_.runs.frame();
        setup_.recorder.set_cells_held(cells_meshes, cells_bytes);
        setup_.recorder.end_frame(back, width, height);
    }
    void present() override { setup_.recorder.present(); }
    void set_vsync(bool on) override { setup_.recorder.set_vsync(on); }
    void flush() override { setup_.recorder.wake(); }
    void drain() override { setup_.recorder.drain(); }
    void shutdown() override { setup_.recorder.shutdown(); }

private:
    void fill_sampled_units(const gpu::Shader& pixel, DrawInfo& info) const;
    // fill_sampled_units, and DrawInfo::samples_target, in one look at each texture.
    void sample_units(const gpu::Shader& pixel, DrawInfo& info) const;

    const BackendSetup setup_;
    // The masks of the pixel constants of the generation and size last asked for (M49, JET2_M49_ANSWERS).
    ScaleMasks masks_;
    uint32_t masks_generation_ = 0, masks_bytes_ = 0;
};

}  // namespace jet2::gxm
