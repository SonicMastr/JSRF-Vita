#include "sink_resources.h"

#include <algorithm>
#include <utility>

#include "present.h"

namespace jet2::gxm {
namespace {

bool is_power_of_two(uint32_t value) { return value != 0 && (value & (value - 1)) == 0; }

}  // namespace

void TextureRecords::log(const std::string& line) const {
    if (log_ != nullptr) log_(log_context_, line.c_str());
}

TextureEntry& TextureRecords::create(gpu::Texture& texture) {
    entries_.push_back(std::make_unique<TextureEntry>());
    TextureEntry& entry = *entries_.back();
    entry.slot = entries_.size() - 1;
    entry.identity = next_identity_++;
    entry.texture = &texture;
    entry.width = texture.desc.width;
    entry.height = texture.desc.height;
    entry.format = texture.desc.format;
    if (texture.target != nullptr)
        describe_target(entry, *texture.target);
    else if (texture.stored != nullptr)
        describe_sampled(entry, *texture.stored);
    if (entry.kind == TextureEntry::Kind::Failed)
        log("gxm: texture " + std::to_string(entry.width) + "x" + std::to_string(entry.height) + " cannot be used");
    texture.render = &entry;
    return entry;
}

void TextureRecords::describe_target(TextureEntry& entry, const jet2gxm::Target& target) {
    uint8_t* memory = target.memory.data;
    if (target.kind == jet2gxm::TargetKind::Depth) {
        if (calls::depth_surface_init(&entry.depth_surface, target.depth, memory))
            entry.kind = TextureEntry::Kind::Depth;
        if (target.samples > 1 && calls::depth_surface_init(&entry.msaa_depth_surface, target.depth_msaa, memory))
            entry.samples = static_cast<uint8_t>(target.samples);
        return;
    }
    if (calls::colour_surface_init(&entry.colour_surface, target.colour, memory) &&
        calls::texture_init_target(&entry.words, target.colour, memory))
        entry.kind = TextureEntry::Kind::Colour;
    entry.facts = TextureShapeFacts{1, false, true, !is_power_of_two(entry.width) || !is_power_of_two(entry.height)};
}

// The words point at memory the resource worker fills; they are made now, and the draw waits for the flag.
void TextureRecords::describe_sampled(TextureEntry& entry, jet2gxm::StoredTexture& stored) {
    const jet2gxm::TexturePlan& plan = stored.plan;
    if (!plan.note.empty()) log("gxm: " + plan.note);
    if (!calls::texture_init(&entry.words, plan, stored.data())) return;
    entry.facts = TextureShapeFacts{plan.levels, plan.faces == 6, plan.shape == jet2gxm::TextureShape::Linear,
                                    !is_power_of_two(plan.width) || !is_power_of_two(plan.height)};
    entry.kind = TextureEntry::Kind::Sampled;
}

void TextureRecords::release(gpu::Texture& texture) {
    TextureEntry* entry = of(&texture);
    if (entry == nullptr) return;
    const size_t slot = entry->slot;
    if (slot + 1 != entries_.size()) {
        entries_[slot] = std::move(entries_.back());
        entries_[slot]->slot = slot;
    }
    entries_.pop_back();
    texture.render = nullptr;
}

SpareDepth::~SpareDepth() {
    for (jet2gxm::MemoryBlock& block : blocks_) memory_.unmap_block(block);
}

DepthSurface* SpareDepth::get(uint32_t width, uint32_t height, std::string& err) {
    if (width <= width_ && height <= height_) return &surface_;
    const uint32_t new_width = std::max({width, width_, kDisplayWidth});
    const uint32_t new_height = std::max({height, height_, kDisplayHeight});
    const jet2gxm::DepthLayout layout = jet2gxm::depth_layout(new_width, new_height);
    jet2gxm::MemoryBlock block;
    const auto map = [&](jet2gxm::MemoryKind kind) {
        return memory_.map_block("gxm-spare-depth", kind, jet2gxm::MemoryAccess::ReadWrite,
                                 jet2gxm::round_to_granule(layout.bytes, kind), block, err);
    };
    // Video memory first. A depth-less target larger than the screen (the graffiti editor's 1024x1024) may not find room
    // there; this depth is never loaded or stored, so where it lies does not change the picture.
    if (!map(jet2gxm::MemoryKind::Cdram) && !map(jet2gxm::MemoryKind::UncachedMain)) return nullptr;
    blocks_.push_back(block);
    if (!calls::depth_surface_init(&surface_, layout, block.base)) {
        err = "gxm: cannot make the spare depth surface";
        return nullptr;
    }
    width_ = new_width;
    height_ = new_height;
    return &surface_;
}

}  // namespace jet2::gxm
