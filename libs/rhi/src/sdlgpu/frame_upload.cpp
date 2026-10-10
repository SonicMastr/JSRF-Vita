#include "sdlgpu/frame_upload.h"

#include <algorithm>
#include <cstring>
#include <limits>

namespace rhi::detail {

FrameUpload::~FrameUpload() {
    if (transfer_) SDL_ReleaseGPUTransferBuffer(device_, transfer_);
    if (buffer_) SDL_ReleaseGPUBuffer(device_, buffer_);
}

// Grows both buffers to hold `size` bytes, in powers of two from kInitialCapacity (initialize() creates them at that
// size). The old buffers are released at once; SDL keeps them until the GPU is done.
bool FrameUpload::reserve(uint32_t size, std::string& err) {
    if (size <= capacity_) return true;
    uint32_t capacity = std::max<uint32_t>(capacity_, kInitialCapacity);
    while (capacity < size) {
        if (capacity > std::numeric_limits<uint32_t>::max() / 2) {
            capacity = size;
            break;
        }
        capacity *= 2;
    }
    if (transfer_) SDL_ReleaseGPUTransferBuffer(device_, transfer_);
    if (buffer_) SDL_ReleaseGPUBuffer(device_, buffer_);
    transfer_ = nullptr;
    buffer_ = nullptr;
    capacity_ = 0;
    SDL_GPUTransferBufferCreateInfo transfer_info{};
    transfer_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    transfer_info.size = capacity;
    transfer_ = SDL_CreateGPUTransferBuffer(device_, &transfer_info);
    SDL_GPUBufferCreateInfo buffer_info{};
    buffer_info.usage = SDL_GPU_BUFFERUSAGE_VERTEX | SDL_GPU_BUFFERUSAGE_INDEX;
    buffer_info.size = capacity;
    buffer_ = SDL_CreateGPUBuffer(device_, &buffer_info);
    if (!transfer_ || !buffer_) {
        err = std::string("cannot create the frame's upload buffers: ") + SDL_GetError();
        return false;
    }
    capacity_ = capacity;
    return true;
}

bool FrameUpload::record(SDL_GPUCommandBuffer* cmd, const FrameList& frame, const TextureStore& textures,
                         std::string& err) {
    const std::vector<uint8_t>& arena = frame.arena();
    // Texture snapshots are separate from vertices on the CPU (M15 memory note). Pack them only into SDL's
    // transfer buffer; their destinations remain textures, while draw offsets still address the original arena.
    uint64_t total = arena.size();
    std::vector<uint32_t> texture_offsets;
    texture_offsets.reserve(frame.texture_updates().size());
    for (const auto& update : frame.texture_updates()) {
        if (update.pixels) {
            total = (total + 3) & ~uint64_t(3);
            if (total + update.data.size > std::numeric_limits<uint32_t>::max()) {
                err = "frame upload exceeds the GPU transfer buffer's addressable storage";
                return false;
            }
            texture_offsets.push_back(uint32_t(total));
            total += update.data.size;
        } else {
            texture_offsets.push_back(update.data.offset);
        }
    }
    if (total == 0) return true;
    const uint32_t size = uint32_t(total);
    if (!reserve(size, err)) return false;
    // cycle = true: an earlier frame still on the GPU may be reading the old contents, so SDL gives us fresh memory
    // instead of waiting for it.
    void* mapped = SDL_MapGPUTransferBuffer(device_, transfer_, true);
    if (!mapped) {
        err = std::string("SDL_MapGPUTransferBuffer: ") + SDL_GetError();
        return false;
    }
    if (!arena.empty()) std::memcpy(mapped, arena.data(), arena.size());
    for (size_t i = 0; i < frame.texture_updates().size(); ++i) {
        const auto& update = frame.texture_updates()[i];
        if (update.pixels)
            std::memcpy(static_cast<uint8_t*>(mapped) + texture_offsets[i], frame.texture_bytes(update), update.data.size);
    }
    SDL_UnmapGPUTransferBuffer(device_, transfer_);

    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
    // Every run keeps its arena offset in the GPU buffer, so the draws' ranges address it unchanged. Only the first
    // upload cycles the buffer (the same reason as above); cycling again would drop the runs already uploaded.
    bool first = true;
    for (const ArenaRange& run : vertex_index_runs(frame)) {
        const SDL_GPUTransferBufferLocation source{transfer_, run.offset};
        const SDL_GPUBufferRegion destination{buffer_, run.offset, run.size};
        SDL_UploadToGPUBuffer(copy, &source, &destination, first);
        first = false;
    }
    for (size_t i = 0; i < frame.texture_updates().size(); ++i) {
        const TextureUpdate& update = frame.texture_updates()[i];
        const TextureDesc* desc = textures.desc(update.id);
        // pixels_per_row and rows_per_layer 0: the data is tightly packed (FrameList::update_texture).
        const SDL_GPUTextureTransferInfo texels{transfer_, texture_offsets[i], 0, 0};
        SDL_GPUTextureRegion level{};
        level.texture = textures.get(update.id);
        level.mip_level = update.mip;
        level.w = std::max<uint32_t>(1, desc->width >> update.mip);
        level.h = std::max<uint32_t>(1, desc->height >> update.mip);
        level.d = 1;
        SDL_UploadToGPUTexture(copy, &texels, &level, false);
    }
    SDL_EndGPUCopyPass(copy);
    return true;
}

}  // namespace rhi::detail
