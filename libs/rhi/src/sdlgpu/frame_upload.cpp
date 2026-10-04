#include "sdlgpu/frame_upload.h"

#include <algorithm>
#include <cstring>

namespace rhi::detail {

std::vector<ArenaRange> vertex_index_runs(const FrameList& frame) {
    std::vector<ArenaRange> ranges;
    for (const DrawCall& d : frame.draws()) {
        if (d.vertices.size != 0) ranges.push_back(d.vertices);
        if (d.indices.size != 0) ranges.push_back(d.indices);
    }
    std::sort(ranges.begin(), ranges.end(),
              [](const ArenaRange& a, const ArenaRange& b) { return a.offset < b.offset; });
    constexpr uint32_t kAlignmentPadding = 3;   // FrameList::append starts each range at a 4-byte boundary
    std::vector<ArenaRange> runs;
    for (const ArenaRange& r : ranges) {
        if (!runs.empty()) {
            ArenaRange& last = runs.back();
            const uint32_t last_end = last.offset + last.size;
            if (r.offset <= last_end + kAlignmentPadding) {
                last.size = std::max(last_end, r.offset + r.size) - last.offset;
                continue;
            }
        }
        runs.push_back(r);
    }
    return runs;
}

FrameUpload::~FrameUpload() {
    if (transfer_) SDL_ReleaseGPUTransferBuffer(device_, transfer_);
    if (buffer_) SDL_ReleaseGPUBuffer(device_, buffer_);
}

// Grows both buffers to hold `size` bytes, in powers of two from kInitialCapacity (initialize() creates them at that
// size). The old buffers are released at once; SDL keeps them until the GPU is done.
bool FrameUpload::reserve(uint32_t size, std::string& err) {
    if (size <= capacity_) return true;
    uint32_t capacity = std::max<uint32_t>(capacity_, kInitialCapacity);
    while (capacity < size) capacity *= 2;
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
    if (arena.empty()) return true;
    const uint32_t size = uint32_t(arena.size());
    if (!reserve(size, err)) return false;
    // cycle = true: an earlier frame still on the GPU may be reading the old contents, so SDL gives us fresh memory
    // instead of waiting for it.
    void* mapped = SDL_MapGPUTransferBuffer(device_, transfer_, true);
    if (!mapped) {
        err = std::string("SDL_MapGPUTransferBuffer: ") + SDL_GetError();
        return false;
    }
    std::memcpy(mapped, arena.data(), size);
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
    for (const TextureUpdate& update : frame.texture_updates()) {
        const TextureDesc* desc = textures.desc(update.id);
        // pixels_per_row and rows_per_layer 0: the data is tightly packed (FrameList::update_texture).
        const SDL_GPUTextureTransferInfo texels{transfer_, update.data.offset, 0, 0};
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
