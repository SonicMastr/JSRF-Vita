#include <atomic>
#include <cstring>
#include <algorithm>
#include <stdexcept>
#include <limits>
#include <utility>

#include "rhi/rhi.h"
#include "arena_reserve.h"

namespace rhi {

namespace detail {

FrameArena::FrameArena(const FrameArena& other) : heap_(other.data(), other.data() + other.size()) {}

FrameArena& FrameArena::operator=(const FrameArena& other) {
    if (this == &other) return *this;
    // A copy owns its bytes: it is never bound, so assigning one over a bound arena lets go of that block (the caller
    // is replacing the recording).
    std::vector<uint8_t> bytes(other.data(), other.data() + other.size());
    heap_.swap(bytes);
    block_ = ArenaBlock{};
    block_size_ = 0;
    spilled_ = false;
    return *this;
}

FrameArena::FrameArena(FrameArena&& other) noexcept
    : heap_(std::move(other.heap_)), block_(other.block_), block_size_(other.block_size_), spilled_(other.spilled_) {
    // The block moves with the recording: the source lets go of it, so it is never lent twice.
    other.heap_.clear();
    other.block_ = ArenaBlock{};
    other.block_size_ = 0;
    other.spilled_ = false;
}

FrameArena& FrameArena::operator=(FrameArena&& other) noexcept {
    if (this == &other) return *this;
    heap_ = std::move(other.heap_);
    block_ = other.block_;
    block_size_ = other.block_size_;
    spilled_ = other.spilled_;
    other.heap_.clear();
    other.block_ = ArenaBlock{};
    other.block_size_ = 0;
    other.spilled_ = false;
    return *this;
}

void FrameArena::bind(const ArenaBlock& block) {
    if (size() != 0) throw std::logic_error("FrameList::bind_block: the recording holds arena bytes");
    // A recycled recording may still hold heap capacity from before; the block replaces it.
    std::vector<uint8_t>().swap(heap_);
    block_ = block;
    block_size_ = 0;
    spilled_ = false;
}

void FrameArena::clear() {
    if (block_.data) {
        block_size_ = 0;
        if (spilled_) std::vector<uint8_t>().swap(heap_);   // a spill is the exception: do not keep its vector
        spilled_ = false;
        return;
    }
    heap_.clear();
}

void FrameArena::reserve(size_t bytes) {
    if (block_.data) return;   // the block is the arena, spilled or not
    reserve_frame_arena(heap_, bytes);
}

void FrameArena::spill(size_t needed) {
    // As a frame over its reservation grows on the heap: 1.5 times the block, or what is needed.
    const size_t extra = block_.bytes / 2;
    const size_t grown = block_.bytes > heap_.max_size() - extra ? heap_.max_size() : block_.bytes + extra;
    reserve_frame_arena(heap_, std::max(needed, grown));
    heap_.assign(block_.data, block_.data + block_size_);
    spilled_ = true;
}

uint8_t* FrameArena::extend(size_t offset, size_t size, const void* source) {
    const size_t needed = offset + size;
    if (in_block()) {
        if (needed <= block_.bytes) {
            // Uncached memory on the Vita: write only what the caller gave, never padding or an allocated range.
            if (source) std::memcpy(block_.data + offset, source, size);
            block_size_ = needed;
            return block_.data + offset;
        }
        spill(needed);
    }
    if (needed > heap_.capacity()) {
        // M15 device memory note: libstdc++ doubles on resize, holding old and new arenas together and
        // exhausting the 64 MiB heap at the title. Explicit 1.5x growth keeps that transient peak lower
        // on every STL; reserve still makes the last-frame size estimate a single allocation normally.
        const size_t capacity = heap_.capacity();
        const size_t extra = capacity / 2;
        const size_t grown = capacity > heap_.max_size() - extra ? heap_.max_size() : capacity + extra;
        reserve_frame_arena(heap_, std::max(needed, grown));
    }
    // Insert constructs the payload from its bytes once; only the alignment padding needs value initialization, and
    // an allocated range is zeroed (resize value-initializes).
    heap_.resize(offset);
    if (source) {
        const auto* input = static_cast<const uint8_t*>(source);
        heap_.insert(heap_.end(), input, input + size);
    } else {
        heap_.resize(needed);
    }
    return heap_.data() + offset;
}

}  // namespace detail

void FrameList::reset() {
    frame_number_ = 0;
    oldest_frame_ = 0;
    commands_.clear();
    passes_.clear();
    arena_.clear();
    texture_creates_.clear();
    texture_updates_.clear();
    texture_destroys_.clear();
    clears_.clear();
    draws_.clear();
    largest_index_.clear();
}

void FrameList::begin_frame(uint64_t frame_number) {
    frame_number_ = frame_number;
    oldest_frame_ = frame_number;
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

namespace {

// The registered resident memory (spec M18-D4.11). Written once by the host before the first frame, read by every
// thread after, so plain atomics with relaxed order are enough: the threads that read it start after it is set.
std::atomic<const uint8_t*> g_resident_base{nullptr};
std::atomic<size_t> g_resident_size{0};

}  // namespace

void set_resident_memory(const void* base, size_t size) {
    g_resident_base.store(static_cast<const uint8_t*>(base), std::memory_order_relaxed);
    g_resident_size.store(base ? size : 0, std::memory_order_relaxed);
}

bool in_resident_memory(const void* bytes, size_t size) {
    const uint8_t* base = g_resident_base.load(std::memory_order_relaxed);
    const size_t limit = g_resident_size.load(std::memory_order_relaxed);
    const auto* p = static_cast<const uint8_t*>(bytes);
    if (!base || !p || p < base) return false;
    const size_t offset = size_t(p - base);
    return offset <= limit && size <= limit - offset;
}

namespace {
std::atomic<uint64_t> g_resident_epoch{0};
}  // namespace

void note_resident_write() {
    g_resident_epoch.fetch_add(1, std::memory_order_release);
}

uint64_t resident_epoch() {
    return g_resident_epoch.load(std::memory_order_acquire);
}

bool FrameList::holds(ArenaRange range) const {
    if (range.resident) return in_resident_memory(range.resident, range.size);
    return uint64_t(range.offset) + range.size <= arena_.size();
}

size_t FrameList::repoint_resident(const uint8_t* span, size_t size, const uint8_t* copy) {
    size_t moved = 0;
    const uintptr_t start = reinterpret_cast<uintptr_t>(span);
    for (DrawCall& draw : draws_) {
        const uint8_t* resident = draw.vertices.resident;
        if (!resident) continue;
        // Compared as integers: the run and the span may be unrelated objects.
        const uintptr_t at = reinterpret_cast<uintptr_t>(resident);
        if (at < start || at - start > size || draw.vertices.size > size - (at - start)) continue;
        draw.vertices = append(copy + (at - start), draw.vertices.size);
        ++moved;
    }
    return moved;
}

ArenaRange FrameList::append(const void* bytes, size_t size) {
    if (size == 0) return ArenaRange{};
    const auto source_address = reinterpret_cast<uintptr_t>(bytes);
    const auto arena_address = reinterpret_cast<uintptr_t>(arena_.data());
    if (arena_.size() != 0 && source_address >= arena_address && source_address - arena_address < arena_.size()) {
        // vector::insert cannot take a range from itself (C++ sequence.reqmts), and growth or a spill moves the
        // arena: keep an offset across the allocation so the source cannot dangle.
        const size_t source_offset = source_address - arena_address;
        const auto range = allocate(size);
        std::memcpy(arena_bytes(range), arena_.data() + source_offset, size);
        return range;
    }
    // Every range starts on a 4-byte boundary. The GPU reads vertices (4-byte floats and colours) and 16-bit indices in
    // place from the uploaded arena, so each element must start naturally aligned.
    const size_t offset = (arena_.size() + 3) & ~size_t(3);
    if (size > arena_.max_size() - offset) throw std::length_error("frame arena exceeds addressable storage");
    arena_.extend(offset, size, bytes);
    return ArenaRange{uint32_t(offset), uint32_t(size)};
}

ArenaRange FrameList::allocate(size_t size) {
    if (size == 0) return ArenaRange{};
    // Every range starts on a 4-byte boundary. The GPU reads vertices (4-byte floats and colours) and 16-bit indices in
    // place from the uploaded arena, so each element must start naturally aligned.
    const size_t offset = (arena_.size() + 3) & ~size_t(3);
    if (size > arena_.max_size() - offset) throw std::length_error("frame arena exceeds addressable storage");
    arena_.extend(offset, size, nullptr);
    return ArenaRange{uint32_t(offset), uint32_t(size)};
}

void FrameList::reserve(size_t arena_bytes, size_t draw_count) {
    arena_.reserve(arena_bytes);
    draws_.reserve(draw_count);
    largest_index_.reserve(draw_count);
    commands_.reserve(draw_count + 8);   // a frame's commands are mostly its draws
}

void FrameList::bind_block(const ArenaBlock& block) { arena_.bind(block); }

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

void FrameList::update_texture(TextureId id, uint32_t mip, std::shared_ptr<const std::vector<uint8_t>> pixels) {
    const size_t size = pixels ? pixels->size() : 0;
    if (size > std::numeric_limits<uint32_t>::max()) throw std::length_error("texture upload exceeds addressable storage");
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
    draw(call, kLargestIndexUnknown);
}

void FrameList::draw(const DrawCall& call, uint32_t largest_index) {
    draws_.push_back(call);
    largest_index_.push_back(largest_index);
    commands_.push_back(Command::Draw);
}

void FrameList::draw(DrawCall&& call, uint32_t largest_index) {
    draws_.push_back(std::move(call));
    largest_index_.push_back(largest_index);
    commands_.push_back(Command::Draw);
}

namespace {

// What moving one of a dropped frame's passes on a target texture into another frame costs there.
struct PassCost {
    bool target = false;   // a pass on a target texture; the back-buffer passes are never moved
    size_t arena_bytes = 0;   // the draws' vertices and indices, each range rounded up to FrameList::append's alignment
    size_t draws = 0;
};

size_t aligned4(size_t bytes) { return (bytes + 3) & ~size_t(3); }

// The cost of each pass of `frame`, in pass order.
std::vector<PassCost> pass_costs(const FrameList& frame) {
    std::vector<PassCost> costs;
    size_t draw = 0;
    for (const Command c : frame.commands()) {
        switch (c) {
            case Command::BeginPass:
                costs.emplace_back();
                costs.back().target = frame.pass_target(costs.size() - 1).color != 0;
                break;
            case Command::Draw: {
                const DrawCall& call = frame.draws()[draw++];
                // A resident run takes no arena bytes (spec M18-D4.11).
                costs.back().arena_bytes += (call.vertices.resident ? 0 : aligned4(call.vertices.size)) +
                                            aligned4(call.indices.size);
                ++costs.back().draws;
                break;
            }
            default:
                break;
        }
    }
    return costs;
}

}  // namespace

AbsorbResult FrameList::absorb_resources(FrameList&& dropped, const AbsorbLimits& limits) {
    // Spec M18-D4.11: whatever moves here may name resident runs of the dropped frame, so this recording now holds it.
    oldest_frame_ = std::min(oldest_frame_, dropped.oldest_frame_);
    // Plan ruling R4: a dropped frame's texture commands must still reach the backend. Spec M8-D3 adds its passes that
    // draw to target textures, with their clears and draws: a target drawn only in that frame would otherwise be
    // sampled later without ever being drawn. Its back-buffer passes are dropped. Everything moved keeps its order.
    //
    // The texture commands cost the receiving frame nothing it must refuse: updates own their pixels. A legacy update
    // whose bytes lie in the dropped arena is copied into this one, and that copy is never skipped. The passes on
    // target textures are the part that can grow without end, so they are moved only while they fit `limits`.
    AbsorbResult result;
    const std::vector<PassCost> costs = pass_costs(dropped);
    std::vector<bool> keep_pass(costs.size(), false);
    {
        size_t legacy_bytes = 0;
        for (const TextureUpdate& u : dropped.texture_updates_)
            if (!u.pixels) legacy_bytes += aligned4(u.data.size);
        const size_t used = aligned4(arena_.size()) + legacy_bytes;
        size_t arena_room = limits.arena_bytes > used ? limits.arena_bytes - used : 0;
        size_t draw_room = limits.draws > draws_.size() ? limits.draws - draws_.size() : 0;
        // From the newest pass back: a newer pass overwrites what an older one drew into the same target, so when
        // not every pass fits it is the older ones that go, and every pass older than the first to be refused goes
        // with it, never leaving a gap.
        bool refused = false;
        for (size_t pass = costs.size(); pass-- > 0;) {
            if (!costs[pass].target) continue;
            if (!refused && costs[pass].arena_bytes <= arena_room && costs[pass].draws <= draw_room) {
                keep_pass[pass] = true;
                arena_room -= costs[pass].arena_bytes;
                draw_room -= costs[pass].draws;
                ++result.passes_moved;
                result.bytes_moved += costs[pass].arena_bytes;
            } else {
                refused = true;
                ++result.passes_discarded;
                result.bytes_discarded += costs[pass].arena_bytes;
            }
        }
    }
    std::vector<Command> moved;
    std::vector<TextureUpdate> updates;
    std::vector<Pass> passes;
    std::vector<ClearOp> clears;
    std::vector<DrawCall> draws;
    std::vector<uint32_t> largest;   // the moved draws' largest indices, beside `draws`
    size_t pass = 0, clear = 0, draw = 0, update = 0;
    bool moving_pass = false;   // inside a pass on a target texture that is moved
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
                moving_pass = keep_pass[pass];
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
                    // A resident run stays where it is (spec M18-D4.11): the receiving frame's recycling covers it.
                    if (!call.vertices.resident)
                        call.vertices = append(dropped.arena_.data() + call.vertices.offset, call.vertices.size);
                    if (call.indices.size != 0)
                        call.indices = append(dropped.arena_.data() + call.indices.offset, call.indices.size);
                    draws.push_back(call);
                    largest.push_back(dropped.largest_index_[draw]);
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
    detail::note_absorption(result.passes_moved, result.passes_discarded, result.bytes_moved,
                            result.bytes_discarded);
    if (moved.empty()) return result;
    // The moved commands come before this frame's own commands of each kind, so their records go first too.
    texture_creates_.insert(texture_creates_.begin(), dropped.texture_creates_.begin(), dropped.texture_creates_.end());
    texture_updates_.insert(texture_updates_.begin(), updates.begin(), updates.end());
    texture_destroys_.insert(texture_destroys_.begin(), dropped.texture_destroys_.begin(),
                             dropped.texture_destroys_.end());
    passes_.insert(passes_.begin(), passes.begin(), passes.end());
    clears_.insert(clears_.begin(), clears.begin(), clears.end());
    draws_.insert(draws_.begin(), draws.begin(), draws.end());
    largest_index_.insert(largest_index_.begin(), largest.begin(), largest.end());
    const bool begins_frame = !commands_.empty() && commands_.front() == Command::BeginFrame;
    commands_.insert(commands_.begin() + (begins_frame ? 1 : 0), moved.begin(), moved.end());
    return result;
}

}  // namespace rhi
