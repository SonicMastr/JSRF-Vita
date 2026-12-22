// The producer's side, on the game thread: one method for each gpu.h operation the render thread must carry out. The
// gpu::Texture, gpu::Shader and gpu::Geometry objects are the device's: it makes them (and reports failure) before
// recording, and frees them when the sink plays their release.
//
// All methods are for one thread only. gpu.h lets compile threads call CreateShader and ShaderCached; with
// ShaderCached always true (renderer design 3) device.cpp creates shaders on the game thread and starts none.
#pragma once

#include <cstdint>
#include <vector>

#include "frame_memory.h"
#include "gpu.h"
#include "records.h"
#include "ring.h"

namespace jet2::gxm {

struct RecorderStats {
    uint64_t draws = 0;           // recorded
    uint64_t dropped_draws = 0;   // the frame's slot was full
    uint64_t failed_uploads = 0;  // no staging memory for a texture or geometry
};

class Recorder {
public:
    Recorder(Ring& ring, FrameSlots& slots, Staging& staging);

    // False (and nothing recorded) when there is no staging memory: the device then fails the creation.
    bool create_texture(gpu::Texture* texture, const gpu::TextureDesc& desc, const gpu::SubData* initial);
    void release_texture(gpu::Texture* texture);  // null is ignored, as gpu.h's Release (all three)
    void clear_colour(gpu::Texture* target, const float rgba[4], const RECT* rects, UINT count);
    void clear_depth(gpu::Texture* target, bool depth, bool stencil, float z, uint8_t s);
    void copy(gpu::Texture* to, gpu::Texture* from);
    // Waits for the render thread to have read the pixels.
    bool read(gpu::Texture* texture, std::vector<uint8_t>& pixels, UINT& width, UINT& height);
    void create_shader(gpu::Shader* shader, gpu::Stage stage, uint16_t attributes);
    void release_shader(gpu::Shader* shader);
    bool create_geometry(gpu::Geometry* geometry, const float* vertices, UINT stride, UINT vertex_count,
                         const uint32_t* indices, UINT index_count);
    void release_geometry(gpu::Geometry* geometry);
    // False when the draw was dropped for want of room in the frame's slot.
    bool submit(const gpu::Draw& draw);
    void end_frame(gpu::Texture* back, UINT width, UINT height);
    // Ends the frame; waits while the render thread is still on the frame before.
    void present();
    void set_vsync(bool on);
    // Records the last record and waits until the sink has shut down; the render thread then returns from run().
    void shutdown();

    uint32_t frame() const { return frame_; }
    const RecorderStats& stats() const { return stats_; }

private:
    // The last constant block written to the slot for one stage, and a cached copy of its bytes: the same bytes again
    // are not copied again (as gpu_vulkan.cpp's Submit). The largest block of device.cpp is a program's header and its
    // 192 registers, 3392 bytes.
    static constexpr uint32_t kCachedConstantBytes = 4096;
    struct LastConstants {
        const uint8_t* at = nullptr;  // in the slot; null: nothing to reuse
        uint32_t bytes = 0;
        uint8_t copy[kCachedConstantBytes];
    };

    template <class Record>
    Record* write(RecordType type, uint32_t bytes = sizeof(Record));
    // The slot's copy of the constants, if the same bytes were written this frame; else null.
    static const uint8_t* reusable(const LastConstants& last, const void* constants, uint32_t bytes);
    static void remember(LastConstants& last, const void* constants, uint32_t bytes, const uint8_t* at);

    Ring& ring_;
    FrameSlots& slots_;
    Staging& staging_;
    RecorderStats stats_;
    uint32_t frame_ = 0;
    bool slot_begun_ = false;
    LastConstants last_vertex_constants_, last_pixel_constants_;
};

}  // namespace jet2::gxm
