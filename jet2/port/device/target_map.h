// An unordered_map from a surface's memory to what the device layer keeps of it, for the question that every texture of
// every draw asks: "is this memory a render target?" It nearly never is. A filter of 256 bits in front says no with a
// multiplication and a bit test, where libstdc++'s lookup is a division by a prime (software on the Cortex-A9), a walk
// of cold nodes and a branch that is hard to predict. device.cpp's two maps of targets are of this type (device_patches.py).
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <unordered_map>

namespace jet2::device {

template <typename T>
class TargetMap {
    using Map = std::unordered_map<size_t, T>;

public:
    using iterator = typename Map::iterator;

    iterator begin() { return map_.begin(); }
    iterator end() { return map_.end(); }
    iterator find(size_t key) { return passed(key) ? map_.find(key) : map_.end(); }
    size_t count(size_t key) const { return passed(key) ? map_.count(key) : 0; }
    T & operator[](size_t key) {
        const uint32_t bit = bit_of(key);
        bits_[bit >> 5] |= 1u << (bit & 31);
        return map_[key];
    }
    void erase(iterator entry) {
        map_.erase(entry);
        refill();
    }
    size_t erase(size_t key) {
        const size_t erased = map_.erase(key);
        if (erased) refill();
        return erased;
    }

    // Whether the filter leaves the question to the map: always for a key in it, seldom for another.
    bool passed(size_t key) const {
        const uint32_t bit = bit_of(key);
        return bits_[bit >> 5] >> (bit & 31) & 1;
    }

private:
    // The top 8 bits of a multiplicative hash: the low bits of the addresses are zeros.
    static uint32_t bit_of(size_t key) { return static_cast<uint32_t>(key) * 0x9E3779B1u >> 24; }

    // Another key may share an erased one's bit, so the filter is made again. Targets come and go with a scene.
    void refill() {
        for (uint32_t & word : bits_) word = 0;
        for (const auto & entry : map_) {
            const uint32_t bit = bit_of(entry.first);
            bits_[bit >> 5] |= 1u << (bit & 31);
        }
    }

    uint32_t bits_[8] = {};
    Map map_;
};

}  // namespace jet2::device
