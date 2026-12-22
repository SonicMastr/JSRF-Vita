#include "textures.h"

#include <algorithm>
#include <cstring>

namespace jet2gxm {

StoredTexture* TextureStore::create(const gpu::TextureDesc& desc, std::string& err) {
    auto texture = std::make_unique<StoredTexture>();
    if (!plan_texture(desc, texture->plan, err)) return nullptr;
    if (!arena_.allocate(texture->plan.bytes, texture->memory, err)) return nullptr;
    textures_.push_back(std::move(texture));
    return textures_.back().get();
}

void TextureStore::note_use(StoredTexture& texture, uint32_t serial) {
    if (!texture.used || serial_after(serial, texture.last_use)) texture.last_use = serial;
    texture.used = true;
}

void TextureStore::release(StoredTexture* texture) {
    if (texture == nullptr || texture->released) return;
    texture->released = true;
    releasing_.push_back(texture);
}

void TextureStore::retire(uint32_t completed_serial) {
    for (size_t i = 0; i < releasing_.size();) {
        StoredTexture* texture = releasing_[i];
        // A conversion job may still be writing it, or a submitted frame reading it.
        if (!texture->converted.load(std::memory_order_acquire) || !can_write(*texture, completed_serial)) {
            ++i;
            continue;
        }
        arena_.release_now(texture->memory);
        releasing_.erase(releasing_.begin() + i);
        textures_.erase(std::find_if(textures_.begin(), textures_.end(),
                                     [&](const std::unique_ptr<StoredTexture>& t) { return t.get() == texture; }));
    }
    arena_.retire(completed_serial);
}

bool stage_source(const TexturePlan& plan, const gpu::SubData* initial, Staging& out, std::string& err) {
    out.bytes.clear();
    out.data.clear();
    if (initial == nullptr) return true;

    const uint32_t wanted = plan.generate_mips ? 1 : plan.levels;
    // Sizes first: the entries point into `bytes`, which must not move while they are filled.
    size_t total = 0;
    for (uint32_t face = 0; face < plan.faces; ++face)
        for (uint32_t i = 0; i < wanted; ++i) {
            const LevelPlan& level = plan.level[i];
            const uint32_t rows = is_block_compressed(plan.texel) ? (level.height + 3) / 4 : level.height;
            total += size_t(row_bytes(plan.texel, level.width)) * rows;
        }
    out.bytes.resize(total);
    out.data.assign(size_t(plan.faces) * plan.supplied_levels, gpu::SubData{nullptr, 0, 0});

    size_t at = 0;
    for (uint32_t face = 0; face < plan.faces; ++face)
        for (uint32_t i = 0; i < wanted; ++i) {
            const size_t index = size_t(face) * plan.supplied_levels + i;
            const gpu::SubData& source = initial[index];
            if (source.data == nullptr) {
                err = "texture data: face " + std::to_string(face) + " level " + std::to_string(i) + " is missing";
                return false;
            }
            const LevelPlan& level = plan.level[i];
            const uint32_t width = row_bytes(plan.texel, level.width);
            const uint32_t rows = is_block_compressed(plan.texel) ? (level.height + 3) / 4 : level.height;
            for (uint32_t y = 0; y < rows; ++y)
                std::memcpy(&out.bytes[at + size_t(y) * width],
                            static_cast<const uint8_t*>(source.data) + size_t(y) * source.rowPitch, width);
            out.data[index] = gpu::SubData{&out.bytes[at], width, width * rows};
            at += size_t(width) * rows;
        }
    return true;
}

}  // namespace jet2gxm
