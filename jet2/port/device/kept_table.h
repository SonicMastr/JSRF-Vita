// What a kept draw reads, in two lines of 32 bytes, found by three multiplies (host/device.cpp's DrawKept). Jet2 keeps
// a GeometryEntry in a std::unordered_map: the key is hashed, then the node's key, hashes, sample, counts, generations,
// verification and frame lie over five or six lines, and a direct-mapped memo in front of the map was missed by many of
// 99th Street's 1270 kept draws (CPU capture m31r-street: DrawKept 4.3 ms a frame, its lookup by itself 1.8 ms).
//
// The map stays what owns an entry. This table is a copy of what a draw of an unchanged entry reads, filled by the long
// way once everything checked out, and dropped (forget) before the long way changes an entry. An entry the game has
// rewritten before is not put here. The frames an entry was drawn in are written here and given back to the full entry
// when the copy leaves the table, so the sweep, which clears the table first, sees them. Only the thread that draws
// touches it.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "geometry_sample.h"

namespace jet2::device {

// The second line: what a draw of the entry needs besides its key.
struct alignas(32) KeptHot {
    const void * geometry;   // the renderer's (gpu::Geometry)
    uint32_t index_written, vertex_written;   // the generations the entry was made at
    uint32_t turn;           // the schedule's frame from which it is verified again (verify.h next_turn)
    uint32_t frame;          // the frame it was last drawn
    uint16_t vertex_count, index_count, low, attributes;
    uint8_t topology;
    uint8_t next_place;      // of the sample (geometry_sample.h): which word of each buffer this use reads
};

// Full: the map's entry, with an unsigned member `frame`. Key: 32 bytes, with indices, vertices, count, first and ==.
template <class Key, class Full>
class KeptTable {
public:
    static constexpr unsigned kSets = 2048, kWays = 2, kSlots = kSets * kWays;
    static constexpr unsigned kNone = ~0u;
    static constexpr uint16_t kNoSlot = 0xFFFF;

    // The draw that came after a draw the last time: a stage draws the same list in the same order every frame, so what
    // the next draw of it reads can be asked for while this one is made (ask).
    struct Then {
        uint32_t vertices = 0, indices = 0;   // the buffers whose generations it looks up
        uint16_t slot = kNoSlot;
    };

    // Three multiplies of the words in which draws differ.
    static unsigned set_of(const Key & key) {
        const uint32_t mixed = uint32_t(key.indices) * 2654435761u ^ uint32_t(key.vertices) * 2246822519u ^
                               (uint32_t(key.count) << 16 ^ uint32_t(key.first)) * 3266489917u;
        return mixed >> (32 - 11);
    }

    // The slot of key, or kNone.
    unsigned find(const Key & key) const {
        const unsigned slot = set_of(key) * kWays;
        if (entries_[slot].key == key) return slot;
        if (entries_[slot + 1].key == key) return slot + 1;
        return kNone;
    }

    KeptHot & hot(unsigned slot) { return entries_[slot].hot; }
    Full * full(unsigned slot) const { return full_[slot]; }
    // The words the draw's buffers had when it was kept (geometry_sample.h; the place to read is in hot).
    const GeometrySample::Words & words(unsigned slot) const { return words_[slot]; }

    // A draw of the entry in slot: it becomes the draw before's next, and its own next of last time is answered.
    const Then & then(unsigned slot, uintptr_t vertices, uintptr_t indices) {
        if (last_ != kNoSlot) then_[last_] = { uint32_t(vertices), uint32_t(indices), uint16_t(slot) };
        last_ = uint16_t(slot);
        return then_[slot];
    }
    // The lines a draw of then's entry reads of this table. A hint only.
    void ask(const Then & then) const {
        if (then.slot == kNoSlot) return;
        const unsigned slot = then.slot;
        __builtin_prefetch(&entries_[slot].key);
        __builtin_prefetch(&entries_[slot].hot);
        __builtin_prefetch(&words_[slot]);
        __builtin_prefetch(&full_[slot]);
        __builtin_prefetch(&then_[slot]);
    }

    // Puts a copy of full's entry under key: in the slot the key has, else in a free one, else in that of the one drawn
    // longer ago.
    void fill(const Key & key, const KeptHot & hot, Full * full, const GeometrySample & samples) {
        unsigned slot = find(key);
        if (slot == kNone) {
            slot = set_of(key) * kWays;
            const bool second = full_[slot] &&
                                (!full_[slot + 1] || int32_t(entries_[slot + 1].hot.frame - entries_[slot].hot.frame) < 0);
            slot += second;
            drop(slot);
        }
        entries_[slot].key = key;
        entries_[slot].hot = hot;
        entries_[slot].hot.next_place = samples.next_place();
        full_[slot] = full;
        words_[slot] = samples.words();
    }

    // Before the full entry of key is changed or dropped.
    void forget(const Key & key) {
        const unsigned slot = find(key);
        if (slot != kNone) drop(slot);
    }

    // Before full entries are erased, and when the table stops being used.
    void clear() {
        for (unsigned slot = 0; slot < kSlots; slot++) drop(slot);
    }

private:
    struct alignas(32) Entry {
        Key key;
        KeptHot hot;
    };

public:
    static constexpr size_t kEntryBytes = sizeof(Entry);

private:
    static_assert(sizeof(void *) != 4 || (sizeof(Key) == 32 && sizeof(Entry) == 64), "two lines");

    void drop(unsigned slot) {
        if (!full_[slot]) return;
        full_[slot]->frame = entries_[slot].hot.frame;
        full_[slot] = nullptr;
        entries_[slot].key = Key{};   // no draw has these: its count is 0
    }

    static_assert(kSets == 1u << 11, "set_of takes eleven bits");
    Entry entries_[kSlots] = {};
    Full * full_[kSlots] = {};
    GeometrySample::Words words_[kSlots];
    static_assert(sizeof(GeometrySample::Words) == 32, "a line");
    Then then_[kSlots];
    uint16_t last_ = kNoSlot;   // the slot of the last draw
};

}  // namespace jet2::device
