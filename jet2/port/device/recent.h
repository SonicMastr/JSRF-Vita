// A direct-mapped cache in front of a std::unordered_map, for a key asked for every draw: a hit costs no division and
// no chain walk (libstdc++ takes the hash modulo a prime, and with a hasher of one's own hashes every node it passes
// again). The map's entries are nodes that stay where they are when it grows, so their addresses last until they are
// erased: whoever erases calls forget() first.
#pragma once

#include <stddef.h>

namespace jet2::device {

template <class Map, unsigned Slots>
class Recent {
public:
    static_assert((Slots & (Slots - 1)) == 0, "a power of two");

    // As map[key], with the key's hash given.
    typename Map::mapped_type & of(Map & map, const typename Map::key_type & key, size_t hash) {
        typename Map::value_type *& entry = entries_[hash & (Slots - 1)];
        if (!entry || !(entry->first == key)) entry = &*map.try_emplace(key).first;
        return entry->second;
    }

    void forget(size_t hash) { entries_[hash & (Slots - 1)] = nullptr; }   // the one entry of a key with this hash
    void forget() {
        for (typename Map::value_type *& entry : entries_) entry = nullptr;
    }

private:
    typename Map::value_type * entries_[Slots] = {};
};

}  // namespace jet2::device
