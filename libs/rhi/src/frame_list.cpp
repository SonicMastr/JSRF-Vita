#include <cstring>
#include <algorithm>
#include <stdexcept>
#include <limits>

#include "rhi/rhi.h"
#include "arena_reserve.h"

namespace rhi {

void FrameList::reset() {
    frame_number_ = 0;
    commands_.clear();
    passes_.clear();
    arena_.clear();
    texture_creates_.clear();
    texture_updates_.clear();
    texture_destroys_.clear();
    clears_.clear();
    draws_.clear();
}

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
    if (size == 0) return ArenaRange{};
    const auto source_address = reinterpret_cast<uintptr_t>(bytes);
    const auto arena_address = reinterpret_cast<uintptr_t>(arena_.data());
    if (source_address >= arena_address && source_address - arena_address < arena_.size()) {
        // vector::insert cannot take a range from itself (C++ sequence.reqmts).
        // Keep an offset across reserve so growth cannot leave a dangling source.
        const size_t source_offset = source_address - arena_address;
        const auto range = allocate(size);
        std::memcpy(arena_bytes(range), arena_.data() + source_offset, size);
        return range;
    }
    // Every range starts on a 4-byte boundary. The GPU reads vertices (4-byte floats and colours) and 16-bit indices in
    // place from the uploaded arena, so each element must start naturally aligned.
    const size_t offset = (arena_.size() + 3) & ~size_t(3);
    if (size > arena_.max_size() - offset) throw std::length_error("frame arena exceeds addressable storage");
    const size_t needed = offset + size;
    if (needed > arena_.capacity()) {
        // M15 device memory note: libstdc++ doubles on resize, holding old and new arenas together and
        // exhausting the 64 MiB heap at the title. Explicit 1.5x growth keeps that transient peak lower
        // on every STL; reserve still makes the last-frame size estimate a single allocation normally.
        const size_t capacity = arena_.capacity();
        const size_t extra = capacity / 2;
        const size_t grown = capacity > arena_.max_size() - extra ? arena_.max_size() : capacity + extra;
        detail::reserve_frame_arena(arena_, std::max(needed, grown));
    }
    // Insert constructs the payload from its bytes once. Only alignment padding
    // needs value initialization. Keep allocate() zero-initializing for its callers.
    arena_.resize(offset);
    const auto* input = static_cast<const uint8_t*>(bytes);
    arena_.insert(arena_.end(), input, input + size);
    return ArenaRange{uint32_t(offset), uint32_t(size)};
}

ArenaRange FrameList::allocate(size_t size) {
    if (size == 0) return ArenaRange{};
    // Every range starts on a 4-byte boundary. The GPU reads vertices (4-byte floats and colours) and 16-bit indices in
    // place from the uploaded arena, so each element must start naturally aligned.
    const size_t offset = (arena_.size() + 3) & ~size_t(3);
    if (size > arena_.max_size() - offset) throw std::length_error("frame arena exceeds addressable storage");
    const size_t needed = offset + size;
    if (needed > arena_.capacity()) {
        // M15 device memory note: libstdc++ doubles on resize, holding old and new arenas together and
        // exhausting the 64 MiB heap at the title. Explicit 1.5x growth keeps that transient peak lower
        // on every STL; reserve still makes the last-frame size estimate a single allocation normally.
        const size_t capacity = arena_.capacity();
        const size_t extra = capacity / 2;
        const size_t grown = capacity > arena_.max_size() - extra ? arena_.max_size() : capacity + extra;
        detail::reserve_frame_arena(arena_, std::max(needed, grown));
    }
    arena_.resize(needed);
    return ArenaRange{uint32_t(offset), uint32_t(size)};
}

void FrameList::reserve(size_t arena_bytes, size_t draw_count) {
    detail::reserve_frame_arena(arena_, arena_bytes);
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

void FrameList::update_texture(TextureId id, uint32_t mip, const void* bytes, size_t size) {
    if (size > std::numeric_limits<uint32_t>::max()) throw std::length_error("texture upload exceeds addressable storage");
    auto pixels = std::make_shared<std::vector<uint8_t>>(size);
    if (size != 0) std::memcpy(pixels->data(), bytes, size);
    texture_updates_.push_back(TextureUpdate{id, mip, {0, uint32_t(size)}, std::move(pixels)});
    commands_.push_back(Command::UpdateTexture);
}

const uint8_t* FrameList::texture_bytes(const TextureUpdate& update) const {
    if (update.pixels) return update.pixels->data() + update.data.offset;
    return arena_.data() + update.data.offset;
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
    // Plan ruling R4: a dropped frame's texture commands must still reach the backend. Spec M8-D3 adds its passes that
    // draw to target textures, with their clears and draws: a target drawn only in that frame would otherwise be
    // sampled later without ever being drawn. Its back-buffer passes are dropped. Everything moved keeps its order.
    std::vector<Command> moved;
    std::vector<TextureUpdate> updates;
    std::vector<Pass> passes;
    std::vector<ClearOp> clears;
    std::vector<DrawCall> draws;
    size_t pass = 0, clear = 0, draw = 0, update = 0;
    bool moving_pass = false;   // inside a pass on a target texture
    for (const Command c : dropped.commands_) {
        switch (c) {
            case Command::CreateTexture:
            case Command::DestroyTexture:
                moved.push_back(c);
                break;
            case Command::UpdateTexture: {
                const TextureUpdate& u = dropped.texture_updates_[update++];
                if (u.pixels) {
                    // Ownership follows the command; immutable bytes need no copy while either frame exists.
                    updates.push_back(u);
                } else {
                    // Legacy ranges point into the dropped arena and must be copied before it is freed.
                    updates.push_back(TextureUpdate{u.id, u.mip, append(dropped.texture_bytes(u), u.data.size)});
                }
                moved.push_back(c);
                break;
            }
            case Command::BeginPass:
                moving_pass = dropped.passes_[pass].target.color != 0;
                if (moving_pass) {
                    passes.push_back(dropped.passes_[pass]);
                    moved.push_back(c);
                }
                ++pass;
                break;
            case Command::Clear:
                if (moving_pass) {
                    clears.push_back(dropped.clears_[clear]);
                    moved.push_back(c);
                }
                ++clear;
                break;
            case Command::Draw:
                if (moving_pass) {
                    DrawCall call = dropped.draws_[draw];
                    call.vertices = append(dropped.arena_.data() + call.vertices.offset, call.vertices.size);
                    if (call.indices.size != 0)
                        call.indices = append(dropped.arena_.data() + call.indices.offset, call.indices.size);
                    draws.push_back(call);
                    moved.push_back(c);
                }
                ++draw;
                break;
            case Command::EndPass:
                if (moving_pass) moved.push_back(c);
                moving_pass = false;
                break;
            default:
                break;   // BeginFrame and Present stay with their frame
        }
    }
    if (moved.empty()) return;
    // The moved commands come before this frame's own commands of each kind, so their records go first too.
    texture_creates_.insert(texture_creates_.begin(), dropped.texture_creates_.begin(), dropped.texture_creates_.end());
    texture_updates_.insert(texture_updates_.begin(), updates.begin(), updates.end());
    texture_destroys_.insert(texture_destroys_.begin(), dropped.texture_destroys_.begin(),
                             dropped.texture_destroys_.end());
    passes_.insert(passes_.begin(), passes.begin(), passes.end());
    clears_.insert(clears_.begin(), clears.begin(), clears.end());
    draws_.insert(draws_.begin(), draws.begin(), draws.end());
    const bool begins_frame = !commands_.empty() && commands_.front() == Command::BeginFrame;
    commands_.insert(commands_.begin() + (begins_frame ? 1 : 0), moved.begin(), moved.end());
}

}  // namespace rhi
