// The D3D front's address map (libs/xd3d8/src/address_map.h): what std::unordered_map gives the texture cache and the
// resident buffers (find, emplace, operator[], erase, and values that stay put), without a division per lookup.
#include <doctest/doctest.h>

#include <cstdint>
#include <random>
#include <unordered_map>
#include <vector>

#include "address_map.h"

using xd3d8::detail::AddressMap;

TEST_CASE("address map: a random run of inserts, erases and lookups agrees with std::unordered_map") {
    // Keys from a small range collide in their probe runs, which exercises the erase's backward shift.
    AddressMap<uint32_t, uint32_t> map;
    std::unordered_map<uint32_t, uint32_t> reference;
    std::mt19937 rng(1234);
    for (int step = 0; step < 200000; ++step) {
        const uint32_t key = (rng() % 3000) * 16 + 0x02000000;
        switch (rng() % 3) {
            case 0: {
                const uint32_t value = rng();
                const auto ours = map.emplace(key, value);
                const auto theirs = reference.emplace(key, value);
                CHECK(ours.second == theirs.second);
                CHECK(*ours.first == theirs.first->second);
                break;
            }
            case 1: CHECK(map.erase(key) == (reference.erase(key) == 1)); break;
            default: {
                const uint32_t* found = map.find(key);
                const auto it = reference.find(key);
                REQUIRE((found != nullptr) == (it != reference.end()));
                if (found) CHECK(*found == it->second);
            }
        }
        if (step % 10000 == 0) CHECK(map.size() == reference.size());
    }
    for (const auto& [key, value] : reference) {
        const uint32_t* found = map.find(key);
        REQUIRE(found);
        CHECK(*found == value);
    }
}

TEST_CASE("address map: values stay where they are while the table grows and other keys come and go") {
    AddressMap<const void*, int> map;
    std::vector<int> owners(5000);
    std::vector<int*> addresses;
    for (size_t i = 0; i < owners.size(); ++i) addresses.push_back(map.emplace(&owners[i], int(i)).first);
    for (size_t i = 0; i < owners.size(); i += 2) CHECK(map.erase(&owners[i]));
    for (size_t i = 1; i < owners.size(); i += 2) {
        CHECK(map.find(&owners[i]) == addresses[i]);
        CHECK(*addresses[i] == int(i));
    }
    // An erased key's node is reused: a new key may take its place, but no surviving value moves.
    int extra = 0;
    map.emplace(&extra, -1);
    for (size_t i = 1; i < owners.size(); i += 2) CHECK(map.find(&owners[i]) == addresses[i]);
    CHECK(map.size() == owners.size() / 2 + 1);
}

TEST_CASE("address map: operator[] value-initializes a new key and finds an old one") {
    struct Entry {
        uint64_t frame;
        uint32_t base;
    };
    AddressMap<uint32_t, Entry> map;
    Entry& made = map[0x02001000];
    CHECK(made.frame == 0);
    CHECK(made.base == 0);
    made.base = 7;
    CHECK(map[0x02001000].base == 7);
    CHECK(&map[0x02001000] == &made);
    CHECK(map.contains(0x02001000));
    CHECK_FALSE(map.contains(0x02002000));
    CHECK(map.find(0x02002000) == nullptr);
    CHECK_FALSE(map.erase(0x02002000));
}
