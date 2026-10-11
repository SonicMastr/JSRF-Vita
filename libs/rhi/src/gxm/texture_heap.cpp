#include "texture_heap.h"
#include "../texture_table.h"
#include <algorithm>
#include <utility>

namespace rhi::gxm {
bool manual_linear_filter(const TextureDesc&, const Sampler& sampler) {
    return sampler.min == Filter::Linear && sampler.mag == Filter::Linear;
}
TextureImage* TextureHeap::find(uint32_t offset) {
    const auto image = std::find_if(images_.begin(), images_.end(), [offset](const TextureImage& value) {
        return value.offset == offset;
    });
    return image == images_.end() ? nullptr : &*image;
}
std::optional<TextureImage> TextureHeap::allocate(TextureId id, const TextureDesc& desc) {
    if (images_.size() >= image_limit_) return std::nullopt;
    // SDK sceGxmTextureInitLinear: implicit row stride aligns width to eight
    // pixels; RGBA8 is four bytes/pixel. Surface and sampled views share this
    // pitch. DF32/S8 uses a 32-sample pitch (SDK surface.h / defs.h), with
    // conservative full border-tile backing for partial renders (M16-D8).
    const bool depth = desc.usage == TextureUsage::DepthTarget;
    const uint32_t alignment = depth ? 32 : 8;
    const uint32_t row_bytes = ((desc.width + alignment - 1) & ~(alignment - 1)) * 4;
    const uint32_t rows = depth ? (desc.height + 31) & ~31u : desc.height;
    const uint64_t plane_bytes = uint64_t(row_bytes) * rows;
    const uint64_t bytes = depth ? plane_bytes + plane_bytes / 4 : plane_bytes;
    if (bytes > capacity_) return std::nullopt;
    uint32_t offset = 0;
    auto position = images_.begin();
    for (; position != images_.end(); ++position) {
        if (uint64_t(offset) + bytes <= position->offset) break;
        offset = position->offset + position->bytes;
    }
    if (uint64_t(offset) + bytes > capacity_) return std::nullopt;
    TextureImage image{id, desc, offset, row_bytes, static_cast<uint32_t>(bytes), 0, true};
    if (depth) image.stencil_offset = static_cast<uint32_t>(plane_bytes);
    images_.insert(position, image);
    return image;
}
void TextureHeap::retire(uint64_t completed) {
    completed_ = std::max(completed_, std::min(completed, serial_));
    images_.erase(std::remove_if(images_.begin(), images_.end(), [this](const TextureImage& image) {
        return !image.current && image.last_fragment <= completed_;
    }), images_.end());
}
uint32_t TextureHeap::resident_bytes() const {
    uint32_t bytes = 0;
    for (const auto& image : images_) bytes += image.bytes;
    return bytes;
}

bool TextureHeap::prepare(const FrameList& frame, uint64_t serial, uint64_t completed,
                          TexturePlan& out, std::string& err, TextureFailure* failure) {
    out = {}; err.clear();
    if (failure) *failure = TextureFailure::Invalid;
    if (serial <= serial_ || serial <= completed || completed < completed_) {
        err = "GXM texture invalid fragment epoch"; return false;
    }
    if (auto problem = validate(frame); !problem.empty()) { err = std::move(problem); return false; }
    auto next = *this;
    next.retire(completed);
    if (auto problem = detail::apply_texture_commands(frame, next.table_); !problem.empty()) {
        err = std::move(problem); return false;
    }
    TexturePlan proposed;
    proposed.draws.reserve(frame.draws().size());
    proposed.passes.reserve(frame.pass_count());
    size_t creates = 0, updates = 0, destroys = 0, draws = 0, passes = 0;
    for (const auto command : frame.commands()) {
        if (command == Command::CreateTexture) {
            const auto& create = frame.texture_creates()[creates++];
            const auto& desc = create.desc;
            const auto format = desc.usage == TextureUsage::DepthTarget ? TextureFormat::D24S8 : TextureFormat::RGBA8;
            if (unsigned(desc.usage) > unsigned(TextureUsage::DepthTarget) || desc.format != format ||
                desc.mip_levels != 1 || desc.width > 4096 || desc.height > 4096) {
                err = "GXM image requires RGBA8 color/sample or D24S8 depth target level zero within 4096x4096"; return false;
            }
            const auto image = next.allocate(create.id, desc);
            if (!image) {
                if (failure) *failure = TextureFailure::BudgetExceeded;
                err = "GXM texture image or byte budget exhausted"; return false;
            }
            next.current_[create.id] = image->offset;
            // Target images are initialized by GPU attachment clears. They
            // must not be filled or uploaded by the CPU before each pass.
            if (desc.usage == TextureUsage::Sampled) proposed.writes.push_back({*image, std::nullopt});
        } else if (command == Command::BeginPass) {
            const auto target = frame.pass_target(passes++);
            TexturePass pass;
            for (unsigned attachment = 0; attachment < 2; ++attachment) {
                const auto id = attachment ? target.depth : target.color;
                if (!id) continue;
                auto* image = next.find(next.current_.at(id));
                // Even an empty/clear-only pass references these bytes. Pin
                // before a later destroy can make the hole reusable.
                image->last_fragment = serial;
                (attachment ? pass.depth : pass.color) = *image;
            }
            proposed.passes.push_back(pass);
        } else if (command == Command::UpdateTexture) {
            const auto index = updates++;
            const auto& update = frame.texture_updates()[index];
            auto* image = next.find(next.current_.at(update.id));
            if (image->last_fragment > next.completed_) {
                const auto desc = image->desc;
                image->current = false;
                const auto replacement = next.allocate(update.id, desc);
                if (!replacement) {
                    if (failure) *failure = TextureFailure::BudgetExceeded;
                    err = "GXM texture copy-on-write budget exhausted"; return false;
                }
                next.current_[update.id] = replacement->offset;
                proposed.writes.push_back({*replacement, std::nullopt, true});
                image = next.find(replacement->offset);
            }
            proposed.writes.push_back({*image, index});
        } else if (command == Command::DestroyTexture) {
            const auto id = frame.texture_destroys()[destroys++];
            next.find(next.current_.at(id))->current = false;
            next.current_.erase(id);
            next.retire(completed);
        } else if (command == Command::Draw) {
            const auto& draw = frame.draws()[draws++];
            TextureDraw textures{};
            for (unsigned slot = 0; slot < textures.size(); ++slot) if (program_reads_texture(draw.program, int(slot))) {
                auto* image = next.find(next.current_.at(draw.textures[slot].texture));
                const auto& sampler = draw.textures[slot].sampler;
                if (sampler.min != sampler.mag) {
                    err = "GXM mixed min/mag texture filters are not qualified"; return false;
                }
                image->last_fragment = serial;
                textures[slot] = *image;
            }
            proposed.draws.push_back(textures);
        }
    }
    next.serial_ = serial;
    *this = std::move(next);
    out = std::move(proposed);
    if (failure) *failure = TextureFailure::None;
    return true;
}
} // namespace rhi::gxm
