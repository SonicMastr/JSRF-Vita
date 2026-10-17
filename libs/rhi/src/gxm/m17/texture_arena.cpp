#include "gxm/m17/texture_arena.h"

#include <algorithm>
#include <cstring>
#include <iterator>

#include "gxm/m17/slot_ring.h"
#include "gxm/m17/texture_layout.h"
#include "texture_table.h"

namespace rhi::gxm::m17 {

namespace {

constexpr uint32_t kMaxExtent = 4096;   // SDK sceGxmTextureInitSwizzled: width and height 1..4096

bool is_power_of_two(uint32_t value) { return value != 0 && (value & (value - 1)) == 0; }

// The number of levels in a full chain down to 1x1.
uint32_t full_chain_levels(const TextureDesc& desc) {
    uint32_t levels = 1;
    for (uint32_t extent = std::max(desc.width, desc.height); extent > 1; extent >>= 1) ++levels;
    return levels;
}

const char* format_name(TextureFormat format) {
    switch (format) {
        case TextureFormat::RGBA8: return "RGBA8";
        case TextureFormat::BC1: return "BC1";
        case TextureFormat::BC2: return "BC2";
        default: return "D24S8";
    }
}

std::string describe(TextureId id, const TextureDesc& desc) {
    return "texture " + std::to_string(id) + " (" + std::to_string(desc.width) + "x" + std::to_string(desc.height) +
           " " + format_name(desc.format) + ", " + std::to_string(desc.mip_levels) + " levels)";
}

// Where level `level` starts inside a texture's swizzled chain (the levels are packed one after another, SDK graphics
// guide 6.5; texture_layout.h).
uint32_t level_offset(const TextureDesc& desc, uint32_t level) {
    uint64_t offset = 0;
    for (uint32_t i = 0; i < level; ++i) offset += swizzled_level_bytes(desc, i);
    return uint32_t(offset);
}

// Writes one tightly packed level into its swizzled place. Every extent is a power of two (create() refuses others), so
// the level's storage extents are the base level's halved, which is what swizzled_level_bytes sizes.
void write_level(const TextureDesc& desc, uint32_t mip, const uint8_t* texels, uint8_t* destination) {
    const uint32_t width = std::max(desc.width >> mip, 1u), height = std::max(desc.height >> mip, 1u);
    if (desc.format == TextureFormat::RGBA8) {
        morton_copy_rgba8(texels, width, height, destination);
        return;
    }
    const uint32_t storage_width = std::max(desc.width >> mip, 4u), storage_height = std::max(desc.height >> mip, 4u);
    reorder_bc(desc.format, texels, width, height, storage_width, storage_height, destination);
}

// Wrap-safe "a is later than b".
bool serial_after(uint32_t a, uint32_t b) { return a != b && uint32_t(a - b) < 0x80000000u; }

}  // namespace

// ---- ExtentAllocator --------------------------------------------------------------------------------------------

ExtentAllocator::ExtentAllocator(uint32_t total_bytes) : total_(total_bytes), free_(total_bytes) {
    if (total_bytes != 0) insert(0, total_bytes);
}

void ExtentAllocator::insert(uint32_t offset, uint32_t bytes) {
    by_offset_.emplace(offset, bytes);
    by_size_.emplace(bytes, offset);
}

void ExtentAllocator::erase(std::map<uint32_t, uint32_t>::iterator it) {
    by_size_.erase({it->second, it->first});
    by_offset_.erase(it);
}

std::optional<uint32_t> ExtentAllocator::allocate(uint32_t bytes) {
    if (bytes == 0) return std::nullopt;
    // The smallest extent that holds `bytes`; (size, offset) ordering makes the lowest offset win among equals.
    const auto fit = by_size_.lower_bound({bytes, 0});
    if (fit == by_size_.end()) return std::nullopt;
    const uint32_t size = fit->first, offset = fit->second;
    erase(by_offset_.find(offset));
    if (size > bytes) insert(offset + bytes, size - bytes);   // the remainder stays at the extent's tail
    free_ -= bytes;
    return offset;
}

bool ExtentAllocator::release(uint32_t offset, uint32_t bytes) {
    if (bytes == 0 || uint64_t(offset) + bytes > total_) return false;
    auto next = by_offset_.lower_bound(offset);
    if (next != by_offset_.end() && uint64_t(offset) + bytes > next->first) return false;   // overlaps free space
    auto previous = next == by_offset_.begin() ? by_offset_.end() : std::prev(next);
    if (previous != by_offset_.end() && uint64_t(previous->first) + previous->second > offset) return false;

    uint32_t start = offset, size = bytes;
    if (previous != by_offset_.end() && previous->first + previous->second == offset) {
        start = previous->first;
        size += previous->second;
        erase(previous);
    }
    if (next != by_offset_.end() && offset + bytes == next->first) {
        size += next->second;
        erase(next);
    }
    insert(start, size);
    free_ += bytes;
    return true;
}

std::vector<std::pair<uint32_t, uint32_t>> ExtentAllocator::extents() const {
    return std::vector<std::pair<uint32_t, uint32_t>>(by_offset_.begin(), by_offset_.end());
}

// ---- TextureArena -----------------------------------------------------------------------------------------------

TextureArena::TextureArena(uint8_t* base, uint32_t bytes, NotificationSource& notifications, uint32_t granule)
    : base_(base), granule_(granule), notifications_(notifications), extents_(bytes) {
    // The census peak is 230 live textures; reserving keeps the O(1) lookups from rehashing in the middle of a frame.
    entries_.reserve(512);
}

bool TextureArena::validate_frame(const FrameList& frame, std::string& err) {
    err = detail::apply_texture_commands(frame, table_);
    return err.empty();
}

uint32_t TextureArena::allocation_bytes(const TextureDesc& desc) const {
    const uint64_t exact = std::max<uint64_t>(swizzled_texture_bytes(desc), 1);
    return uint32_t((exact + granule_ - 1) / granule_ * granule_);
}

bool TextureArena::in_flight(const Revision& revision, uint32_t notified) const {
    return revision.used && serial_pending(notified, revision.last_use);
}

void TextureArena::note_peak() {
    const uint32_t allocated = extents_.total_bytes() - extents_.free_bytes();
    stats_.peak_allocated_bytes = std::max(stats_.peak_allocated_bytes, allocated);
    stats_.peak_images = std::max(stats_.peak_images, entries_.size());
}

void TextureArena::retire_up_to(uint32_t notified) {
    for (auto it = parked_.begin(); it != parked_.end();) {
        if (serial_pending(notified, it->serial)) {
            ++it;
            continue;
        }
        extents_.release(it->offset, it->bytes);
        ++stats_.retired_revisions;
        it = parked_.erase(it);
    }
}

void TextureArena::retire() { retire_up_to(notifications_.current()); }

void TextureArena::release_revision(const Revision& revision) {
    if (in_flight(revision, notifications_.current())) {
        parked_.push_back({revision.place.offset, revision.place.bytes, revision.last_use});
    } else {
        extents_.release(revision.place.offset, revision.place.bytes);
    }
}

std::optional<uint32_t> TextureArena::place(uint32_t bytes, const std::string& what, std::string& err) {
    if (const auto offset = extents_.allocate(bytes)) {
        note_peak();
        return offset;
    }
    // Spec M17-D3, D5: retire what the notification word has reached, wait once, retry once, then fail.
    retire_up_to(notifications_.current());
    if (const auto offset = extents_.allocate(bytes)) {
        note_peak();
        return offset;
    }
    // The wait names the newest submitted scene, never an older parked one: sceGxmNotificationWait completes only when
    // the word equals the value (gxm/init.h, spec M17-D2), and the word passes an older serial as later scenes end, but
    // cannot pass the newest one while this thread, the only one that submits scenes, waits. It also frees every
    // submitted parked revision at once. A scene still being built has no EndScene yet and its notification never
    // arrives, so revisions parked behind it are not waited for.
    bool any_submitted = false;
    uint32_t parked_bytes = 0, unsubmitted_bytes = 0;
    for (const Parked& parked : parked_) {
        parked_bytes += parked.bytes;
        if (!scene_submitted(parked.serial)) unsubmitted_bytes += parked.bytes;
        else any_submitted = true;
    }
    if (any_submitted) {
        ++stats_.waits;
        notifications_.wait(submitted_);
        retire_up_to(notifications_.current());
        if (const auto offset = extents_.allocate(bytes)) {
            note_peak();
            return offset;
        }
    }
    ++stats_.failures;
    err = "texture arena: no room for " + std::to_string(bytes) + " bytes for " + what + ": " +
          std::to_string(extents_.free_bytes()) + " bytes free in " + std::to_string(extents_.extent_count()) +
          " extents, largest " + std::to_string(extents_.largest_free()) + "; " + std::to_string(parked_bytes) +
          " bytes parked behind scenes the GPU has not finished (" + std::to_string(unsubmitted_bytes) +
          " not yet submitted); arena " + std::to_string(extents_.total_bytes()) + " bytes";
    return std::nullopt;
}

bool TextureArena::create(TextureId id, const TextureDesc& desc, std::string& err) {
    const std::string name = "texture " + std::to_string(id);
    if (desc.usage != TextureUsage::Sampled) {
        err = name + ": a render target is not placed in the texture arena";
        return false;
    }
    if (desc.format != TextureFormat::RGBA8 && desc.format != TextureFormat::BC1 && desc.format != TextureFormat::BC2) {
        err = name + ": the texture arena holds RGBA8, BC1 and BC2 textures";
        return false;
    }
    const std::string size = std::to_string(desc.width) + "x" + std::to_string(desc.height);
    if (desc.width == 0 || desc.height == 0 || desc.width > kMaxExtent || desc.height > kMaxExtent) {
        err = name + ": Sampled texture " + size + " is outside 1..4096 a side";
        return false;
    }
    if (!is_power_of_two(desc.width) || !is_power_of_two(desc.height)) {
        err = name + ": Sampled texture " + size + " is not a power of two (spec M17-D7: xd3d8 creates none)";
        return false;
    }
    if (desc.mip_levels == 0 || desc.mip_levels > full_chain_levels(desc)) {
        err = name + ": " + std::to_string(desc.mip_levels) + " mip levels do not fit a " + size + " texture";
        return false;
    }
    if (entries_.count(id) != 0) {
        err = name + " already exists in the texture arena";
        return false;
    }
    const uint32_t bytes = allocation_bytes(desc);
    const auto offset = place(bytes, describe(id, desc), err);
    if (!offset) return false;

    Entry entry;
    entry.desc = desc;
    entry.current.place = {*offset, bytes, next_revision_++};
    entries_.emplace(id, entry);
    ++stats_.creates;
    note_peak();
    return true;
}

bool TextureArena::update(TextureId id, uint32_t mip, const uint8_t* texels, size_t size, std::string& err) {
    const std::string name = "texture " + std::to_string(id);
    const auto found = entries_.find(id);
    if (found == entries_.end()) {
        err = "UpdateTexture of " + name + ", which the texture arena does not hold";
        return false;
    }
    Entry& entry = found->second;
    const TextureDesc& desc = entry.desc;
    if (mip >= desc.mip_levels) {
        err = "UpdateTexture of " + name + ": no mip level " + std::to_string(mip);
        return false;
    }
    const uint32_t expected = texture_level_size(desc, mip);
    if (size != expected) {
        err = "UpdateTexture of " + name + " mip " + std::to_string(mip) + ": " + std::to_string(size) +
              " bytes, expected " + std::to_string(expected);
        return false;
    }

    if (in_flight(entry.current, notifications_.current())) {
        // Copy on write (spec M17-D7). A scene the GPU has not finished samples this revision, so it keeps its
        // texels; the update goes to a new revision and the old one is freed when that scene is done.
        const uint32_t bytes = entry.current.place.bytes;
        const auto offset = place(bytes, describe(id, desc) + ", copy on write", err);
        if (!offset) return false;
        Revision fresh;
        fresh.place = {*offset, bytes, next_revision_++};
        if (desc.mip_levels > 1) {
            // Keep every level but the replaced one: the two runs on either side of it. A revision that was sampled
            // has all its levels written (note_use completes them), so these runs are the rest of the chain.
            const uint32_t level_start = level_offset(desc, mip);
            const uint32_t level_end = level_start + uint32_t(swizzled_level_bytes(desc, mip));
            const uint32_t chain_end = uint32_t(swizzled_texture_bytes(desc));
            const uint8_t* old_bytes = base_ + entry.current.place.offset;
            uint8_t* new_bytes = base_ + fresh.place.offset;
            std::memcpy(new_bytes, old_bytes, level_start);
            std::memcpy(new_bytes + level_end, old_bytes + level_end, chain_end - level_end);
            stats_.copied_bytes += level_start + (chain_end - level_end);
            fresh.written_levels = entry.current.written_levels & ~(1u << mip);
        }
        parked_.push_back({entry.current.place.offset, entry.current.place.bytes, entry.current.last_use});
        entry.current = fresh;
        ++stats_.copy_on_write;
    } else {
        ++stats_.in_place_updates;
    }

    write_level(desc, mip, texels, base_ + entry.current.place.offset + level_offset(desc, mip));
    entry.current.written_levels |= 1u << mip;
    // Only a level the arena accepted counts towards the texture's alpha (opaque_alpha.h; M17-D7, D20).
    entry.alpha.update(desc, mip, texels, size);
    stats_.uploaded_bytes += size;
    ++stats_.updates;
    return true;
}

bool TextureArena::destroy(TextureId id, std::string& err) {
    const auto found = entries_.find(id);
    if (found == entries_.end()) {
        err = "DestroyTexture of texture " + std::to_string(id) + ", which the texture arena does not hold";
        return false;
    }
    release_revision(found->second.current);
    entries_.erase(found);
    ++stats_.destroys;
    return true;
}

std::optional<TextureRevision> TextureArena::note_use(TextureId id, uint32_t scene_serial) {
    const auto found = entries_.find(id);
    if (found == entries_.end()) return std::nullopt;
    Entry& entry = found->second;
    Revision& revision = entry.current;
    if (!revision.used) {
        // First use: a level nobody wrote reads as zeros (and a complete texture costs nothing).
        for (uint32_t level = 0; level < entry.desc.mip_levels; ++level) {
            if (revision.written_levels & (1u << level)) continue;
            const uint32_t bytes = uint32_t(swizzled_level_bytes(entry.desc, level));
            std::memset(base_ + revision.place.offset + level_offset(entry.desc, level), 0, bytes);
            revision.written_levels |= 1u << level;
            stats_.zero_filled_bytes += bytes;
        }
        revision.used = true;
        revision.last_use = scene_serial;
    } else if (serial_after(scene_serial, revision.last_use)) {
        revision.last_use = scene_serial;
    }
    return revision.place;
}

std::optional<TextureRevision> TextureArena::revision(TextureId id) const {
    const auto found = entries_.find(id);
    if (found == entries_.end()) return std::nullopt;
    return found->second.current.place;
}

const TextureDesc* TextureArena::desc(TextureId id) const {
    const auto found = entries_.find(id);
    return found == entries_.end() ? nullptr : &found->second.desc;
}

bool TextureArena::opaque_alpha(TextureId id) const {
    if (id == 0) return true;   // an unbound stage samples the opaque white texture (spec M17-D7)
    const auto found = entries_.find(id);
    return found != entries_.end() && found->second.alpha.all_opaque(found->second.desc);
}

TextureArenaStats TextureArena::stats() const {
    TextureArenaStats result = stats_;
    result.allocated_bytes = extents_.total_bytes() - extents_.free_bytes();
    result.parked_bytes = 0;
    for (const Parked& parked : parked_) result.parked_bytes += parked.bytes;
    result.images = entries_.size();
    return result;
}

}  // namespace rhi::gxm::m17
