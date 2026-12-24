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

    // Three multiplies of the words in which draws differ.
    static unsigned set_of_words(uint32_t indices, uint32_t vertices, uint32_t count, uint32_t first) {
        const uint32_t mixed = indices * 2654435761u ^ vertices * 2246822519u ^ (count << 16 ^ first) * 3266489917u;
        return mixed >> (32 - 11);
    }
    static unsigned set_of(const Key & key) {
        return set_of_words(uint32_t(key.indices), uint32_t(key.vertices), uint32_t(key.count), uint32_t(key.first));
    }

    // Asks for the lines a find in this set reads, ahead of it (JET2_M56_ASK). Only a hint: nothing is read.
    void ask(unsigned set) const {
        const unsigned slot = set * kWays;
        for (unsigned way = 0; way < kWays; way++) {
            __builtin_prefetch(&entries_[slot + way].key);
            __builtin_prefetch(&entries_[slot + way].hot);
        }
        __builtin_prefetch(&full_[slot]);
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
    // Whether a draw of slot looks at its buffers' words in this frame: every second one, half of the sets in each
    // (JET2_M45_LOOKS). A look costs two cache misses here and two on the verify worker's core.
    static bool looks_in(unsigned slot, uint32_t frame) { return ((slot / kWays ^ frame) & 1) != 0; }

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
};

}  // namespace jet2::device
