// The producer's side, on the game thread: one method for each gpu.h operation the render thread must carry out. The
// gpu::Texture, gpu::Shader and gpu::Geometry objects are the device's: it makes them (and reports failure) before
// recording, and frees them when the sink plays their release.
//
// A draw's constants and streamed vertices go into the frame slots, whose blocks the recorder allocates and the render
// thread writes, from fill records (records.h); JET2_GXM_SLOT_FILL=device has the recorder write them at once.
//
// All methods are for one thread only. gpu.h lets compile threads call CreateShader and ShaderCached; with
// ShaderCached always true (renderer design 3) device.cpp creates shaders on the game thread and starts none.
#pragma once

#include <cstdint>
#include <vector>

#include "constants_mirror.h"
#include "frame_memory.h"
#include "frame_slots.h"
#include "gpu.h"
#include "gpu_progress.h"
#include "records.h"
#include "ring.h"
#include "slot_fill.h"

namespace jet2::gxm {

struct RecorderStats {
    uint64_t draws = 0;           // recorded
    uint64_t dropped_draws = 0;   // the frame's slots could not hold them
    uint64_t failed_uploads = 0;  // no staging memory for a texture or geometry
    uint64_t slot_bytes = 0;      // written to the frame slots
    // slot_bytes by kind. A block is one draw's new part of that kind; a reused constant block is not one.
    uint64_t vertex_constant_bytes = 0, vertex_constant_blocks = 0;
    uint64_t pixel_constant_bytes = 0, pixel_constant_blocks = 0;
    uint64_t stream_bytes = 0, stream_blocks = 0;  // the vertices and indices of draws that bring them
    // What of it the render thread is left to write: the FillSlot records and their bytes, and the FillConstants records
    // and the rows they carry (a block's rows that changed)
    uint64_t fill_slot_records = 0, fill_slot_bytes = 0;
    uint64_t fill_constant_records = 0, fill_constant_rows = 0;
    uint64_t slot_overflows = 0;  // extra slots taken by frames that filled theirs
    uint64_t gpu_waits = 0;       // times the game thread waited for the GPU to leave a slot
    uint64_t gpu_wait_ns = 0;
};

// What the device knows about a draw beyond gpu::Draw.
struct DrawInfo {
    DrawInfo() = default;
    // Everything as the draw says it, and no generation known.
    explicit DrawInfo(const gpu::Draw& d) {
        for (int i = 0; i < 4; i++) {
            textures[i] = d.textures[i];
            samplers[i] = &d.samplers[i];
        }
    }
    // A generation names the content of a constant block: the same non-zero number again, with the same size, means the
    // same bytes, and the block already in the slot is used without looking at them. 0: unknown, copy. device.cpp
    // supplies the numbers (device_patches.py).
    uint32_t vertex_generation = 0, pixel_generation = 0;
    // The uniform buffer the program reads (objects.h Shader::buffer_bytes): the block is at least this large, zero
    // past the draw's constants.
    uint32_t vertex_buffer_bytes = 0, pixel_buffer_bytes = 0;
    bool without_blur = false;                  // DrawRecord::without_blur
    bool without_scale = false;                 // DrawRecord::without_scale
    bool blend_off = false;                     // DrawRecord::blend_off
    uint8_t alpha = 0;                          // DrawRecord::alpha
    gpu::Texture* textures[4] = {};             // instead of the draw's (white stand-ins)
    const gpu::Sampler* samplers[4] = {};       // for each texture that is set; valid during submit
};

class Recorder {
public:
    // `progress` is the render thread's report of finished frames, which frees the slots for reuse.
    Recorder(Ring& ring, jet2gxm::FrameSlots& slots, Staging& staging, GpuProgress& progress,
             SlotFill fill = SlotFill::kRender);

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
    // False when the draw was dropped for want of room in the frame's slots. Waits for the GPU when the slot it needs
    // next is still being read.
    bool submit(const gpu::Draw& draw, const DrawInfo& info);
    bool submit(const gpu::Draw& draw) { return submit(draw, DrawInfo(draw)); }
    void end_frame(gpu::Texture* back, UINT width, UINT height);
    // Ends the frame; waits while the render thread is still on the frame before.
    void present();
    void set_vsync(bool on);
    // Records the last record and waits until the sink has shut down; the render thread then returns from run().
    void shutdown();

    uint32_t frame() const { return frame_; }
    // The frame whose completion makes a release recorded now safe: no draw recorded so far is read later than it.
    uint32_t release_frame() const { return frame_ + (ended_ ? 1u : 0u); }
    RecorderStats stats() const {
        RecorderStats stats = stats_;
        stats.slot_overflows = slots_.stats().spilled_slots;
        return stats;
    }

private:
    // The last constant block written to the slot for one stage, to use again while its generation stands.
    struct LastConstants {
        const uint8_t* at = nullptr;  // in the slot; null: nothing to reuse
        uint32_t generation = 0;
        uint32_t bytes = 0;           // the draw's constants in it
        uint32_t block_bytes = 0;     // and the zero-filled size
    };

    template <class Record>
    Record* write(RecordType type, uint32_t bytes = sizeof(Record));
    // The slot's copy of one stage's constants, if it serves this draw; else null. `size` receives the uniform
    // buffer's size: 0 when the draw needs none.
    static const uint8_t* reusable(const LastConstants& last, const void* constants, uint32_t bytes,
                                   uint32_t generation, uint32_t buffer_bytes, uint32_t& size);
    // Each writes `bytes`, then `zeros` zero bytes, into the slot at `to`: by a record for the render thread, or at once
    // (SlotFill::kDevice, or when they do not fit a record). The vertex constants' record carries only the rows that
    // differ from the block before.
    void write_vertex_constants(uint8_t* to, const void* constants, uint32_t bytes, uint32_t zeros);
    void write_slot(uint8_t* to, const void* from, uint32_t bytes, uint32_t zeros);
    // The draw's indices, `index_count` of them in `bytes`: narrowed to 16 bits or a strip made into lines on the way.
    void write_indices(uint8_t* to, const gpu::Draw& d, uint32_t index_count, bool strip, bool index32, uint32_t bytes);
    // A FillSlot record for `bytes` at `to`: the caller writes the bytes where this says and commits it. Null when the
    // slot is to be written at once.
    uint8_t* begin_fill(uint8_t* to, uint32_t bytes, uint32_t zeros);
    static void write_now(uint8_t* to, const void* from, uint32_t bytes, uint32_t zeros);
    // Bytes of the current frame's slot, waiting for the GPU if need be; null if the slots can never hold them.
    uint8_t* allocate(uint32_t bytes);
    void wait_for_gpu(uint32_t frame);

    Ring& ring_;
    jet2gxm::FrameSlots& slots_;
    Staging& staging_;
    GpuProgress& progress_;
    const SlotFill fill_;
    // The vertex constants as the player holds them, and the rows of the next record that differ (constants_mirror.h)
    ConstantsMirror vertex_mirror_{kFillSlotInlineBytes};
    std::vector<uint8_t> runs_;
    RecorderStats stats_;
    uint32_t frame_ = 0;
    bool slot_begun_ = false;
    bool ended_ = false;  // end_frame recorded, present not yet
    LastConstants last_vertex_constants_, last_pixel_constants_;
};

}  // namespace jet2::gxm
