#pragma once
// A map from an integer key (a guest address, a host pointer, an id or a packed 64-bit key) to a value, for per-draw
// lookups: the D3D front's texture cache and resident buffers, and the GXM renderer's prepared textures, texture arena,
// resident mirror and scans. std::unordered_map takes the key modulo a prime bucket count at every lookup, which on the
// Cortex-A9 (no divide instruction) is a call to __aeabi_uidivmod. This one hashes by one multiplication
// (Fibonacci hashing: the key times 2^32 / phi, the top bits of the product) into a power-of-two table and probes
// linearly; an erase shifts the probe run behind it back (no tombstones).
//
// Values stay where they are until their key is erased, as unordered_map's nodes do: they live in a deque, which never
// moves an element when it grows, and the table holds only their indices. Callers keep references and pointers to them.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <type_traits>
#include <utility>
#include <vector>

namespace rhi {

template <typename Key, typename Value>
class AddressMap {
    static_assert(std::is_integral<Key>::value || std::is_pointer<Key>::value, "a key: an integer or a pointer");

public:
    // The value of `key`, or nullptr.
    Value* find(Key key) {
        const uint32_t slot = slot_of(key);
        return slot == kNone ? nullptr : &nodes_[table_[slot] - 1].value;
    }
    const Value* find(Key key) const { return const_cast<AddressMap*>(this)->find(key); }
    bool contains(Key key) const { return slot_of(key) != kNone; }

    // The value of `key`, value-initialized when it had none.
    Value& operator[](Key key) { return *emplace(key, Value{}).first; }
    // Inserts `value` for `key` unless it has one; the key's value, and whether it was inserted.
    std::pair<Value*, bool> emplace(Key key, const Value& value) {
        if (Value* found = find(key)) return {found, false};
        if ((count_ + 1) * 2 > table_.size()) grow();
        uint32_t node;
        if (free_.empty()) {
            node = uint32_t(nodes_.size());
            nodes_.push_back(Node{key, value});
        } else {
            node = free_.back();
            free_.pop_back();
            nodes_[node] = Node{key, value};
        }
        place(key, node);
        ++count_;
        return {&nodes_[node].value, true};
    }
    // Forgets `key` and its value; false when it had none. Every other value stays where it is.
    bool erase(Key key) {
        uint32_t slot = slot_of(key);
        if (slot == kNone) return false;
        free_.push_back(table_[slot] - 1);
        // Backward-shift deletion: each later entry of the probe run that may move into the hole does.
        const uint32_t mask = uint32_t(table_.size() - 1);
        for (uint32_t next = (slot + 1) & mask; table_[next] != 0; next = (next + 1) & mask) {
            const uint32_t home = home_of(nodes_[table_[next] - 1].key);
            // `next` may move to `slot` when its home does not lie in (slot, next], cyclically.
            const bool home_between = slot <= next ? (slot < home && home <= next) : (slot < home || home <= next);
            if (!home_between) {
                table_[slot] = table_[next];
                slot = next;
            }
        }
        table_[slot] = 0;
        --count_;
        return true;
    }
    size_t size() const { return count_; }
    bool empty() const { return count_ == 0; }
    // Forgets every key; the table keeps its size.
    void clear() {
        nodes_.clear();
        free_.clear();
        std::fill(table_.begin(), table_.end(), 0u);
        count_ = 0;
    }
    // Sizes the table for `count` keys without a later grow.
    void reserve(size_t count) {
        while (count * 2 > table_.size()) grow();
    }

private:
    struct Node {
        Key key;
        Value value;
    };
    static constexpr uint32_t kNone = UINT32_MAX;

    // The key as 64 bits: an integer as it is (a 64-bit key keeps its high half on a 32-bit host), a pointer through
    // uintptr_t.
    static uint64_t widen(Key key) {
        if constexpr (std::is_pointer<Key>::value) return uint64_t(uintptr_t(key));
        else return uint64_t(key);
    }
    // The key's home slot: the top bits of its 32-bit image times 2^32 / phi (the two halves of 64 bits folded).
    uint32_t home_of(Key key) const {
        const uint64_t wide = widen(key);
        const uint32_t narrow = uint32_t(wide ^ (wide >> 32));
        return uint32_t(narrow * 0x9E3779B9u) >> shift_;
    }
    uint32_t slot_of(Key key) const {
        if (table_.empty()) return kNone;
        const uint32_t mask = uint32_t(table_.size() - 1);
        for (uint32_t slot = home_of(key); table_[slot] != 0; slot = (slot + 1) & mask)
            if (nodes_[table_[slot] - 1].key == key) return slot;
        return kNone;
    }
    void place(Key key, uint32_t node) {
        const uint32_t mask = uint32_t(table_.size() - 1);
        uint32_t slot = home_of(key);
        while (table_[slot] != 0) slot = (slot + 1) & mask;
        table_[slot] = node + 1;
    }
    // Doubles the table (16 slots first) and places every key again; the values do not move.
    void grow() {
        const size_t slots = table_.empty() ? 16 : table_.size() * 2;
        unsigned bits = 0;
        while ((size_t(1) << bits) < slots) ++bits;
        std::vector<uint32_t> old = std::move(table_);
        table_.assign(slots, 0);
        shift_ = 32 - bits;
        for (const uint32_t entry : old)
            if (entry != 0) place(nodes_[entry - 1].key, entry - 1);
    }

    std::deque<Node> nodes_;
    std::vector<uint32_t> free_;    // indices of erased nodes, reused first
    std::vector<uint32_t> table_;   // node index + 1 per slot, 0 for an empty one; a power of two in size
    size_t count_ = 0;
    unsigned shift_ = 32;
};

}  // namespace rhi
