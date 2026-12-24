// The gpu::Device (Jet2 host/gpu.h, from the user's clone) of the GXM renderer, the half on the device layer's thread:
// the thread that runs Jet2's Direct3D device layer, which is the device thread, or the game thread without one
// (calls/engine.h). The renderer's files mean that thread by the name. This half does as little as it can for each
// call: it allocates what the call creates, writes a record into the ring (encode.h) and returns. The render thread
// (render_platform.h) plays the records into libgxm.
//
// What each call records is in records.h; what it does besides is beside each method. All methods are for the game
// thread only: gpu.h lets compile threads call CreateShader, but device.cpp starts none while ShaderCached is true.
#pragma once

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#include "bank.h"
#include "encode.h"
#include "frame_slots.h"
#include "geometry.h"
#include "gpu.h"
#include "gpu_progress.h"
#include "memory.h"
#include "objects.h"
#include "render_platform.h"
#include "resources.h"
#include "ring.h"
#include "run_pass.h"
#include "scans.h"
#include "stats.h"
#include "targets.h"
#include "textures.h"

namespace jet2::gxm {

struct GxmOptions {
    std::string bank_path;          // the shader bank (bank.h), built on the user's machine
    std::string reference_bank_path;  // the frame compare's second programs (JET2_REFERENCE_BANK); empty: no compare
    std::string miss_path;          // where shaders missing from it are appended; empty: they are only counted
    uint32_t ring_bytes = 1u << 20;                       // a power of two (ring.h)
    uint32_t slot_bytes = jet2gxm::kFrameSlotBytes;       // one of the three frame slots (memory.h's budget)
    void (*log)(const char* line) = nullptr;              // null: nothing is logged
    uint64_t stats_interval_ns = 1000000000u;             // jet2_gxm_log_stats
    // The most staging bytes that wait for the scan thread; a creation past it is scanned at once (scan_queue.h). It
    // bounds the game's heap the waiting blocks hold, and the worker's line of the log says how often it is reached.
    uint64_t scan_limit_bytes = 8u << 20;
    // The memory of the staging blocks, which are written whole as soon as they are taken. The Vita's is not zeroed
    // first (jet2_platform.h alloc_unset), as its malloc's is.
    void* (*staging_alloc)(size_t bytes) = std::malloc;
    void (*staging_free)(void* block) = std::free;
    bool census = false;   // count and keep what the census lines want, as JET2_GXM_CENSUS=1 asks
};

// Texture and geometry data on its way to the render thread: plain cached heap memory. A block the scan thread reads
// too is shared, and freed by whichever of the two releases it last.
class HeapStaging : public Staging {
public:
    HeapStaging() = default;
    HeapStaging(void* (*alloc)(size_t), void (*free)(void*)) : alloc_(alloc), free_(free) {}
    void* allocate(uint32_t bytes) override;
    void release(void* block) override;
    bool share(void* block) override;
    uint32_t live() const { return live_.load(std::memory_order_relaxed); }   // blocks not freed yet

private:
    void* (*alloc_)(size_t) = std::malloc;
    void (*free_)(void*) = std::free;
    std::atomic<uint32_t> live_{0};
};

class GxmDevice final : public gpu::Device {
public:
    ~GxmDevice() override;  // records the shutdown, waits for the render thread, frees everything

    const char* Name() override { return "gxm"; }
    // Storage is allocated here (textures.h, targets.h), so that a failure is known at once; the data goes to staging
    // and the resource worker fills the storage. Null for what the Vita cannot hold (HDR formats) or out of memory.
    gpu::Texture* CreateTexture(const gpu::TextureDesc& desc, const gpu::SubData* initial) override;
    // Freed once the frame it is recorded in is done on the GPU.
    void Release(gpu::Texture* texture) override;
    void ClearColour(gpu::Texture* target, const float rgba[4], const RECT* rects, UINT count) override;
    void ClearDepth(gpu::Texture* target, bool depth, bool stencil, float z, uint8_t s) override;
    void Copy(gpu::Texture* to, gpu::Texture* from) override;
    // Waits for the render thread and the GPU: screenshots only.
    bool Read(gpu::Texture* texture, std::vector<uint8_t>& pixels, UINT& width, UINT& height) override;
    // A lookup in the bank by the source's hash; never compiles and never fails (programs.h resolve_shader).
    gpu::Shader* CreateShader(gpu::Stage stage, const std::string& source, uint16_t attributes) override;
    bool ShaderCached(gpu::Stage, const std::string&) override { return true; }  // so device.cpp never waits for one
    gpu::Geometry* CreateGeometry(const float* vertices, UINT stride, UINT vertex_count, const uint32_t* indices,
                                  UINT index_count) override;
    void Release(gpu::Geometry* geometry) override;
    void Submit(const gpu::Draw& draw) override;
    UINT Samples(UINT) override { return 1; }  // targets are single-sampled (targets.h)
    void EndFrame(gpu::Texture* back, UINT width, UINT height) override;
    // Ends the frame record. Waits while the render thread is still on the frame before: at most one frame ahead.
    void Present() override;
    void SetVSync(bool on) override;
    void Resize(UINT, UINT) override {}  // the Vita's screen does not change

    // Waits until the render thread has played everything recorded.
    void drain();
    Stats stats() const;
    // Logs what happened since the last line, when options.stats_interval_ns has passed.
    void log_stats();

private:
    friend std::unique_ptr<GxmDevice> make_gxm_device(std::unique_ptr<RenderPlatform>, const GxmOptions&, uint32_t,
                                                      uint32_t);
    struct Impl;
    GxmDevice(std::unique_ptr<RenderPlatform> platform, const GxmOptions& options);
    bool init(uint32_t width, uint32_t height);

    void log(const std::string& line) const;
    bool load_bank();
    void read_rows_mode();   // JET2_GXM_ROWS
    void read_pack_mode();   // JET2_GXM_PACK
    void read_runs_mode();   // JET2_GXM_RUNS
    void start_scans();      // JET2_GXM_SCANS
    void start_decisions();  // JET2_GXM_ENCODE
    void plan_constants(gpu::Shader& shader, const std::string& source, uint16_t attributes);
    bool make_stand_in_textures();
    // Gives the draw white textures where the pixel program samples and the game bound nothing usable.
    void fill_sampled_units(const gpu::Shader& pixel, DrawInfo& info) const;
    // The draw's textures, targets and geometry are in use until the GPU is done with this frame.
    void note_use(gpu::Texture* texture);
    void note_use(gpu::Geometry* geometry);
    // Allocates the texture's or target's storage; false with `error`.
    bool allocate_storage(gpu::Texture& texture, std::string& error);
    void release_storage(gpu::Texture& texture);
    // A job for the scan thread over `block`, a staging block of `bytes` bytes that the Recorder shared.
    std::unique_ptr<ScanJob> scan_job(void* block, uint32_t bytes) const;
    // Once a frame: the results of the scans the thread has run go into their objects.
    void publish_scans();
    // Takes a scan's results into the object: what this thread keeps, at once, and returns the rest for the decisions.
    std::unique_ptr<ScanResult> publish(gpu::Texture& texture, TextureScan&& scan);
    std::unique_ptr<ScanResult> publish(gpu::Geometry& geometry, GeometryScan&& scan);
    // Frees what was released in frames the GPU has finished.
    void retire();
    // Waits for the GPU to finish the frames presented and frees what that allows. False when there is nothing to wait
    // for. For an allocation that failed.
    bool reclaim();

    std::unique_ptr<Impl> impl_;
};

// The device over a render platform: maps its memory, loads the bank, starts the render thread. Null, with the reason
// logged, when any of that fails.
std::unique_ptr<GxmDevice> make_gxm_device(std::unique_ptr<RenderPlatform> platform, const GxmOptions& options,
                                           uint32_t width, uint32_t height);

}  // namespace jet2::gxm

namespace gpu {
// The Vita's device (gpu_gxm_vita.cpp), with the signature of CreateVulkan. Null when it cannot be made.
Device* CreateGxmDevice(SDL_Window* window, UINT width, UINT height);
}  // namespace gpu

// Logs the device's counters once a second; the host calls it as often as it likes. No device: nothing.
extern "C" void jet2_gxm_log_stats(void);
// The next CreateGeometry's vertices hold one float4 an attribute of `attributes` (bit n for ATTRn), in ascending order,
// made of the game's types types[n] (16 entries). The mesh is then stored in the game's formats (vertex_layout.h). The
// patched Watch of device.cpp calls it just before CreateGeometry, on the thread that makes it. No device: nothing.
extern "C" void jet2_gxm_vertex_types(const unsigned char* types, unsigned attributes);
// The next CreateGeometry's draws are of this gpu::Topology and its vertices of these attributes, for its runs
// (run_pass.h). The patched Watch calls it with jet2_gxm_vertex_types. No device: nothing.
extern "C" void jet2_gxm_geometry_topology(unsigned topology, unsigned attributes);
// The geometry memory the CreateGeometry just made got, so that device.cpp counts what the arena gave; `float4_bytes`
// when it made none (another renderer, or it failed). Once a mesh.
extern "C" unsigned jet2_gxm_geometry_bytes(unsigned float4_bytes);
