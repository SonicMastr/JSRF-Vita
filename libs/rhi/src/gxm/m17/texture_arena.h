#pragma once
// The M17 texture arena (spec M17-D7, D3; plan Task 28): the portable half. No libgxm call, no <psp2/...> include.
//
// Every Sampled texture lives in one CDRAM block of 24 MiB (spec M17-D3: "texture arena, best fit, 64-byte granules").
// The CPU writes a texture's levels straight into it, already in the swizzled order the GPU reads (texture_layout.h),
// and the Vita core builds the SceGxmTexture control words over the revision this class names. The class owns no
// memory: it is given the block (a mapped CDRAM span on the device, a std::vector in tests) and a way to read and wait
// on the fragment notification word (NotificationSource), and decides everything else:
//
//  - Placement. A texture takes swizzled_texture_bytes() rounded up to the granule (64 bytes, a multiple of the SDK's
//    SCE_GXM_TEXTURE_ALIGNMENT of 16). ExtentAllocator picks the smallest free extent that fits (best fit, the lowest
//    offset among equals) and merges neighbours when an extent is freed. See ExtentAllocator for why best fit.
//  - An O(1) id map. Entries live in an unordered_map keyed by TextureId; nothing walks a list per draw or per update.
//  - Copy on write. A texture the GPU may still sample (a draw noted it with a scene serial the notification word has
//    not reached) is never written in place: an update gives it a new revision, copies the levels it keeps, and parks
//    the old revision until that scene is done, so the frames in flight keep the old texels (plan Review Focus).
//  - Retirement by notification. A parked revision, and a destroyed texture's, is freed when
//    serial_pending(notified, serial) turns false (the wrap-safe test of slot_ring.h, spec M17-D5).
//  - Exhaustion. A placement that does not fit retires what the notification word has reached, then, when a parked
//    revision's scene was submitted, waits ONCE for the newest submitted scene (the only serial a wait may name, spec
//    M17-D2), retires again and tries once more; failing that it returns an error that names the bytes (spec M17-D3,
//    M17-D5). Nothing here ever blocks otherwise.
//  - Alpha. Each texture keeps a TextureAlphaLevels for the opaque-alpha certificate (M17-D20); every accepted level
//    upload updates it, as GLES2's TextureStore does (gles2/texture_store.cpp). Render targets are not in this arena.
//
// A revision's first use zero-fills the levels the CPU never wrote, so a partial mip chain samples as zeros and runs are
// repeatable; a texture whose every level was uploaded costs no extra write.
#include <rhi/rhi.h>

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <rhi/address_map.h>
#include <vector>

#include "opaque_alpha.h"

namespace rhi::gxm::m17 {

constexpr uint32_t kTextureArenaBytes = 24u << 20;   // spec M17-D3, from the census (19,886,080 bytes x 1.25)
constexpr uint32_t kTextureGranule = 64;             // spec M17-D3

// The fragment notification word, as the arena sees it. On the device `current()` reads the word the scenes signal and
// `wait()` is sceGxmNotificationWait; tests script both.
class NotificationSource {
public:
    virtual ~NotificationSource() = default;
    // The notification word now.
    virtual uint32_t current() const = 0;
    // Blocks until the scene with this serial is done, so that serial_pending(current(), serial) is false afterwards.
    // False when the wait failed. The caller passes only the newest submitted serial: on the device the wait completes
    // when the word equals the value (spec M17-D2), and the word cannot pass that serial while the caller waits.
    virtual bool wait(uint32_t serial) = 0;
};

// Free extents of a byte range: best fit, merge on free. Offsets and sizes are in bytes and the caller keeps them
// granule multiples.
//
// Why best fit (spec M17-D3). The census peak is 230 textures in 19.9 MB, most of them small and a few large (the
// 1 MiB end of the range is a handful of 512x512 images), created and destroyed in bursts at level loads. First fit
// scatters small textures through the front of the arena and leaves every hole just a little too small for the next
// large one; best fit takes the hole that wastes the least, so a small texture fills a small hole and the big holes
// survive for the big textures. Picking the lowest offset among equal sizes keeps results repeatable, and splitting an
// extent from its front keeps the remainder low and next to the live textures. A segregated-fit scheme would match
// this at fixed granule classes but needs a size-class table for sizes that run from 64 bytes to several MiB; the
// two ordered containers below give best fit in O(log n) with no table.
class ExtentAllocator {
public:
    explicit ExtentAllocator(uint32_t total_bytes);

    // The offset of `bytes` (non-zero), or nullopt when no single free extent holds them.
    std::optional<uint32_t> allocate(uint32_t bytes);
    // Returns an extent allocated earlier. False (and nothing changes) when it overlaps free space or leaves the range.
    bool release(uint32_t offset, uint32_t bytes);

    uint32_t total_bytes() const { return total_; }
    uint32_t free_bytes() const { return free_; }
    uint32_t largest_free() const { return by_size_.empty() ? 0 : by_size_.rbegin()->first; }
    size_t extent_count() const { return by_offset_.size(); }
    // The free extents in offset order, for tests.
    std::vector<std::pair<uint32_t, uint32_t>> extents() const;

private:
    void insert(uint32_t offset, uint32_t bytes);
    void erase(std::map<uint32_t, uint32_t>::iterator it);

    uint32_t total_;
    uint32_t free_;
    std::map<uint32_t, uint32_t> by_offset_;       // offset -> size
    std::set<std::pair<uint32_t, uint32_t>> by_size_;   // (size, offset)
};

// Where a texture's texels are now. `number` is unique for the arena's life, so a memo of prepared control words keyed
// by (revision number, sampler key) (spec M17-D7) never meets a stale entry after a copy on write.
struct TextureRevision {
    uint32_t offset = 0;   // from the arena base; a multiple of the granule
    uint32_t bytes = 0;    // the allocation: swizzled_texture_bytes rounded up to the granule
    uint64_t number = 0;
};

struct TextureArenaStats {
    uint64_t creates = 0, destroys = 0;
    uint64_t updates = 0;
    uint64_t in_place_updates = 0;      // updates written into a revision the GPU cannot be sampling
    uint64_t copy_on_write = 0;         // updates that gave the texture a new revision
    uint64_t uploaded_bytes = 0;        // texel bytes accepted from the game (tightly packed, before swizzling)
    uint64_t copied_bytes = 0;          // bytes kept from the old revision by a copy on write
    uint64_t zero_filled_bytes = 0;     // never-written levels cleared at a revision's first use
    uint64_t retired_revisions = 0;
    uint64_t waits = 0;                 // NotificationSource::wait calls (at most one per failed placement)
    uint64_t failures = 0;              // placements that failed after the wait
    uint32_t allocated_bytes = 0;       // live and parked revisions
    uint32_t peak_allocated_bytes = 0;
    uint32_t parked_bytes = 0;          // revisions waiting for a notification
    size_t images = 0;                  // live textures
    size_t peak_images = 0;
};

class TextureArena {
public:
    // `base` is the start of the `bytes`-byte block the arena writes. The block is the caller's; it must outlive the
    // arena. `notifications` is not owned either.
    TextureArena(uint8_t* base, uint32_t bytes, NotificationSource& notifications, uint32_t granule = kTextureGranule);

    // The frame-level checks every backend shares (rhi::detail::apply_texture_commands, run on this arena's own
    // TextureTable): live ids, level sizes, bindings. The renderer calls it before it walks a frame. A refused frame
    // changes nothing here. It checks the frame, not the arena: a texture the arena then cannot place fails in create().
    bool validate_frame(const FrameList& frame, std::string& err);

    // CreateTexture. Refuses (naming the texture and its size): a texture that is not Sampled (targets live in the
    // render-target pool), one outside 1..4096 a side, a mip count past the chain, a format other than RGBA8/BC1/BC2,
    // and a non-power-of-two size (spec M17-D7: xd3d8 creates none).
    bool create(TextureId id, const TextureDesc& desc, std::string& err);
    // UpdateTexture: one whole level, tightly packed, swizzled into the arena. A texture the GPU may still sample gets
    // a new revision first (copy on write). On failure nothing about the texture changed, alpha included.
    bool update(TextureId id, uint32_t mip, const uint8_t* texels, size_t size, std::string& err);
    // DestroyTexture. The revision is freed now, or when the notification word reaches its last use.
    bool destroy(TextureId id, std::string& err);

    // A draw (or anything the GPU will read) samples this texture in the scene with this serial. Returns the revision
    // to bind, or nullopt for an unknown id. The first use of a revision clears its unwritten levels.
    std::optional<TextureRevision> note_use(TextureId id, uint32_t scene_serial);
    // The highest scene serial handed to sceGxmEndScene. Only a scene at or below it can be waited for.
    void note_submitted(uint32_t scene_serial) { submitted_ = scene_serial; }
    // Frees every parked revision whose scene the notification word has reached. The core calls it once per frame.
    void retire();

    std::optional<TextureRevision> revision(TextureId id) const;
    const TextureDesc* desc(TextureId id) const;
    // The opaque-alpha certificate (spec M17-D20). Unbound (id 0) samples the opaque white texture, so it holds;
    // an unknown id, a target or a texture with an unwritten or non-opaque level does not.
    bool opaque_alpha(TextureId id) const;

    uint8_t* data(const TextureRevision& revision) const { return base_ + revision.offset; }
    TextureArenaStats stats() const;
    const ExtentAllocator& extents() const { return extents_; }
    uint32_t granule() const { return granule_; }
    // The bytes create() reserves for a texture: swizzled_texture_bytes rounded up to the granule (at least one granule).
    uint32_t allocation_bytes(const TextureDesc& desc) const;

private:
    struct Revision {
        TextureRevision place;
        bool used = false;           // some scene has been told to sample it
        uint32_t last_use = 0;       // that scene's serial (the latest, wrap-safe)
        uint32_t written_levels = 0; // bit n: level n holds texels (uploaded, or zero-filled at first use)
    };
    struct Entry {
        TextureDesc desc;
        Revision current;
        detail::TextureAlphaLevels alpha;
    };
    struct Parked {
        uint32_t offset = 0, bytes = 0;
        uint32_t serial = 0;         // free when the notification word reaches it
    };

    bool in_flight(const Revision& revision, uint32_t notified) const;
    bool scene_submitted(uint32_t serial) const { return int32_t(submitted_ - serial) >= 0; }
    // Place `bytes`: try, retire, wait once for a submitted parked scene, try again. `what` names the request in the
    // error ("texture 7 (64x64 RGBA8, copy on write)"), which also names the bytes.
    std::optional<uint32_t> place(uint32_t bytes, const std::string& what, std::string& err);
    void retire_up_to(uint32_t notified);
    // Gives a revision's extent back now, or parks it until its last scene is done.
    void release_revision(const Revision& revision);
    void note_peak();

    uint8_t* base_;
    uint32_t granule_;
    NotificationSource& notifications_;
    ExtentAllocator extents_;
    detail::TextureTable table_;
    AddressMap<TextureId, Entry> entries_;   // no division per lookup on the Cortex-A9 (rhi/address_map.h)
    std::vector<Parked> parked_;
    uint64_t next_revision_ = 1;
    uint32_t submitted_ = 0;
    TextureArenaStats stats_;
};

}  // namespace rhi::gxm::m17
