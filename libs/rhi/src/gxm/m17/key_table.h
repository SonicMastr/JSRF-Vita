#pragma once
// M17 native GXM renderer: program keys interned to small ids (K1 of the device bring-up, notes
// 2026-10-17-m17-gxm-spikes.md "Render-thread cost per draw"). Portable code.
//
// The bring-up measured about 245 us of render-thread work per draw, much of it in keys: every NV2A draw copied its
// program's XVS words (about 2 KB) into its key, and the program cache built a string of every key's canonical bytes and
// hashed it to find the patched programs. Interned, a key is copied and hashed once per distinct key; a draw then carries
// three small integers, and two draws name the same program exactly when their ids are equal.
//
// Ids are dense from 1 in first-seen order and never reused or forgotten: a run sees a few dozen keys (the census counted
// 28-29 vertex and 16-18 fragment keys per route, spikes note "Census, full model"). 0 means none.
#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>

#include "gxm/blend_keys.h"
#include "gxm/m17/program_key_types.h"

namespace rhi::gxm::m17 {

using KeyId = uint32_t;

// A draw's keys as ids of one KeyTable.
struct DrawKeyIds {
    KeyId vertex = 0;
    KeyId fragment = 0;
    KeyId strict_fallback = 0;   // the strict program a bounded NV2A draw falls back to (M17-D11); 0 when there is none

    friend bool operator==(const DrawKeyIds& a, const DrawKeyIds& b) {
        return a.vertex == b.vertex && a.fragment == b.fragment && a.strict_fallback == b.strict_fallback;
    }
    friend bool operator!=(const DrawKeyIds& a, const DrawKeyIds& b) { return !(a == b); }
};

// What the program cache patches one pair of programs for (program_cache_vita.h): the draw's interned keys, the id the
// cache gave its vertex inputs, and its effective blend packed by blend_bits.
struct PairKey {
    DrawKeyIds keys;
    KeyId inputs = 0;
    uint32_t blend = 0;

    friend bool operator==(const PairKey& a, const PairKey& b) {
        return a.keys == b.keys && a.inputs == b.inputs && a.blend == b.blend;
    }
    friend bool operator!=(const PairKey& a, const PairKey& b) { return !(a == b); }
};

// Every field BlendKey compares, in one word: enabled (1 bit), mask (4), op (3), src, dst, alpha_src, alpha_dst (4
// each; BlendFactor has 11 values, BlendOp 5, and rhi::validate refuses any other).
uint32_t blend_bits(const BlendKey& blend);

// Hashes of exactly the fields equality reads, word by word, with no allocation (hash_key in program_keys.h hashes the
// canonical bytes, which it has to build first). Equal values hash equal; the tables confirm a match with ==.
uint64_t key_hash(const VertexProgramKey& key);
uint64_t key_hash(const FragmentProgramKey& key);
uint64_t key_hash(const PairKey& key);

// The word-at-a-time hash behind them, for other values a table interns (vertex_inputs.h key_hash): each word is mixed
// in with a multiply by an odd constant (the 64-bit golden ratio), and finish() spreads every word into the low bits,
// which pick the slot.
class KeyHasher {
public:
    void add(uint64_t word) { state_ = (state_ ^ word) * 0x9E3779B97F4A7C15ull; }
    uint64_t finish() const {
        uint64_t h = state_;
        h ^= h >> 32;
        h *= 0xD6E8FEB86659FD93ull;
        h ^= h >> 32;
        return h;
    }

private:
    uint64_t state_ = 0x243F6A8885A308D3ull;
};

// Gives each distinct value an id. Open addressing over a power-of-two slot table that is never more than half full;
// the values live in a deque, so a reference to one stays valid while others are added.
template <class Value>
class IdMap {
public:
    // The id of `value`, whose key_hash is `hash`; a new value gets the next id.
    KeyId intern(const Value& value, uint64_t hash) {
        if (slots_.empty()) slots_.assign(kInitialSlots, 0);
        const size_t mask = slots_.size() - 1;
        size_t slot = size_t(hash) & mask;
        for (; slots_[slot] != 0; slot = (slot + 1) & mask) {
            const KeyId id = slots_[slot];
            if (hashes_[id - 1] == hash && values_[id - 1] == value) return id;
        }
        values_.push_back(value);
        hashes_.push_back(hash);
        const KeyId id = KeyId(values_.size());
        if (values_.size() * 2 > slots_.size()) {
            grow();   // places every id again, this one included
        } else {
            slots_[slot] = id;
        }
        return id;
    }
    const Value& at(KeyId id) const { return values_[id - 1]; }
    size_t size() const { return values_.size(); }

private:
    static constexpr size_t kInitialSlots = 64;
    void grow() {
        slots_.assign(slots_.size() * 2, 0);
        const size_t mask = slots_.size() - 1;
        for (KeyId id = 1; id <= KeyId(values_.size()); ++id) {
            size_t slot = size_t(hashes_[id - 1]) & mask;
            while (slots_[slot] != 0) slot = (slot + 1) & mask;
            slots_[slot] = id;
        }
    }

    std::deque<Value> values_;
    std::vector<uint64_t> hashes_;   // by id - 1
    std::vector<KeyId> slots_;       // 0 is an empty slot
};

// The interned vertex and fragment keys of one renderer (or collector). Single-threaded.
class KeyTable {
public:
    // Each first compares with the key it interned last, which consecutive draws mostly repeat.
    KeyId intern(const VertexProgramKey& key);
    KeyId intern(const FragmentProgramKey& key);
    DrawKeyIds intern(const DrawKeys& keys);

    const VertexProgramKey& vertex(KeyId id) const { return vertices_.at(id); }
    const FragmentProgramKey& fragment(KeyId id) const { return fragments_.at(id); }
    // The keys `ids` stand for (a copy: for the miss path, the collector and tests).
    DrawKeys keys(const DrawKeyIds& ids) const;

    size_t vertex_count() const { return vertices_.size(); }
    size_t fragment_count() const { return fragments_.size(); }

private:
    IdMap<VertexProgramKey> vertices_;
    IdMap<FragmentProgramKey> fragments_;
    KeyId last_vertex_ = 0, last_fragment_ = 0;
};

}  // namespace rhi::gxm::m17
