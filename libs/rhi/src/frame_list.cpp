#include <cstring>

#include "rhi/rhi.h"

namespace rhi {

void FrameList::begin_frame(uint64_t frame_number) {
    frame_number_ = frame_number;
    commands_.push_back(Command::BeginFrame);
}

void FrameList::begin_pass(Target target, const ClearOp& clear) {
    passes_.push_back(Pass{target, clear});
    commands_.push_back(Command::BeginPass);
}

void FrameList::end_pass() {
    commands_.push_back(Command::EndPass);
}

void FrameList::present() {
    commands_.push_back(Command::Present);
}

ArenaRange FrameList::append(const void* bytes, size_t size) {
    const ArenaRange range = allocate(size);
    if (size != 0) std::memcpy(arena_bytes(range), bytes, size);
    return range;
}

ArenaRange FrameList::allocate(size_t size) {
    if (size == 0) return ArenaRange{};
    // Every range starts on a 4-byte boundary. The GPU reads vertices (4-byte floats and colours) and 16-bit indices in
    // place from the uploaded arena, so each element must start naturally aligned.
    const size_t offset = (arena_.size() + 3) & ~size_t(3);
    arena_.resize(offset + size);
    return ArenaRange{uint32_t(offset), uint32_t(size)};
}

void FrameList::reserve(size_t arena_bytes, size_t draw_count) {
    arena_.reserve(arena_bytes);
    draws_.reserve(draw_count);
    commands_.reserve(draw_count + 8);   // a frame's commands are mostly its draws
}

void FrameList::create_texture(TextureId id, const TextureDesc& desc) {
    texture_creates_.push_back(TextureCreate{id, desc});
    commands_.push_back(Command::CreateTexture);
}

void FrameList::update_texture(TextureId id, uint32_t mip, ArenaRange data) {
    texture_updates_.push_back(TextureUpdate{id, mip, data});
    commands_.push_back(Command::UpdateTexture);
}

void FrameList::destroy_texture(TextureId id) {
    texture_destroys_.push_back(id);
    commands_.push_back(Command::DestroyTexture);
}

void FrameList::clear(const ClearOp& op) {
    clears_.push_back(op);
    commands_.push_back(Command::Clear);
}

void FrameList::draw(const DrawCall& call) {
    draws_.push_back(call);
    commands_.push_back(Command::Draw);
}

void FrameList::absorb_resources(FrameList&& dropped) {
    std::vector<Command> moved;
    for (const Command c : dropped.commands_) {
        if (c == Command::CreateTexture || c == Command::UpdateTexture || c == Command::DestroyTexture)
            moved.push_back(c);
    }
    if (moved.empty()) return;
    // The dropped frame's updates point into its own arena; copy each level into this arena and point there.
    std::vector<TextureUpdate> updates;
    for (const TextureUpdate& u : dropped.texture_updates_) {
        const ArenaRange data = append(dropped.arena_.data() + u.data.offset, u.data.size);
        updates.push_back(TextureUpdate{u.id, u.mip, data});
    }
    // The moved commands come before this frame's own commands of each kind, so their records go first too.
    texture_creates_.insert(texture_creates_.begin(), dropped.texture_creates_.begin(), dropped.texture_creates_.end());
    texture_updates_.insert(texture_updates_.begin(), updates.begin(), updates.end());
    texture_destroys_.insert(texture_destroys_.begin(), dropped.texture_destroys_.begin(),
                             dropped.texture_destroys_.end());
    const bool begins_frame = !commands_.empty() && commands_.front() == Command::BeginFrame;
    commands_.insert(commands_.begin() + (begins_frame ? 1 : 0), moved.begin(), moved.end());
}

}  // namespace rhi
