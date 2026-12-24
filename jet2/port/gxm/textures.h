#pragma once
// Sampled textures: their storage in the texture arena, a copy of the caller's data for a conversion job, and release
// once both the conversion and the GPU are done. No libgxm call here (textures_vita.h makes the SceGxmTexture).
//
// Use (the device's job):
//   texture = store.create(desc)                 device layer's thread
//   stage_source(texture->plan, initial, staging) device layer's thread; CreateTexture may then return
//   convert_image(..., texture->data(), ...)     any thread (textures_convert.h), then store.mark_converted(texture)
//   store.note_use(*texture, serial)             when a draw of frame `serial` samples it; the consumer must not submit
//                                                that draw before the conversion is done
//   store.release(texture)                       gpu::Device::Release
//   store.retire(completed_serial)               once a frame; frees what is done
// gpu.h has no update call (the game releases and creates again). For an in-place update use convert_region, only
// while can_write() is true.
//
// Threads: every method is the device layer's (gpu_gxm.h), except mark_converted, which a worker may call.
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "memory.h"
#include "textures_convert.h"

namespace jet2gxm {

struct StoredTexture {
    TexturePlan plan;
    Allocation memory;
    uint32_t last_use = 0;   // the latest frame whose draws sample it
    bool used = false;
    bool released = false;
    std::atomic<bool> converted{false};

    uint8_t* data() const { return memory.data; }
};

class TextureStore {
public:
    explicit TextureStore(GpuArena& arena) : arena_(arena) {}

    // Storage for the desc, not yet written. Null and `err` when the Vita cannot hold it or the arena is full (then
    // arena.waiting_can_help() says whether waiting for the GPU could free enough).
    StoredTexture* create(const gpu::TextureDesc& desc, std::string& err);
    void mark_converted(StoredTexture* texture) { texture->converted.store(true, std::memory_order_release); }
    void note_use(StoredTexture& texture, uint32_t serial);
    bool can_write(const StoredTexture& texture, uint32_t completed_serial) const {
        return !texture.used || serial_reached(completed_serial, texture.last_use);
    }
    void release(StoredTexture* texture);
    // Frees released textures whose conversion is done and whose last frame has finished.
    void retire(uint32_t completed_serial);
    size_t live_count() const { return textures_.size(); }

private:
    GpuArena& arena_;
    std::vector<std::unique_ptr<StoredTexture>> textures_;   // live and waiting to be freed
    std::vector<StoredTexture*> releasing_;
};

// A copy of the caller's data that a conversion can read after the caller has returned: tight rows, one entry per
// subresource of the desc (faces first, each with plan.supplied_levels), empty entries for levels the plan drops.
struct Staging {
    std::vector<uint8_t> bytes;
    std::vector<gpu::SubData> data;   // empty when there is no initial data
};
bool stage_source(const TexturePlan& plan, const gpu::SubData* initial, Staging& out, std::string& err);

}  // namespace jet2gxm
