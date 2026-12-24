// The map of render targets with a filter in front (device/target_map.h) against the map it replaces.
#include <stdint.h>

#include <algorithm>
#include <random>
#include <unordered_map>
#include <vector>

#include "doctest.h"
#include "target_map.h"

using jet2::device::TargetMap;

TEST_CASE("target map: what was put in is found, and nothing else") {
    TargetMap<int> map;
    CHECK(map.find(0x02000000) == map.end());
    CHECK(map.count(0x02000000) == 0);
    map[0x02000000] = 7;
    REQUIRE(map.find(0x02000000) != map.end());
    CHECK(map.find(0x02000000)->second == 7);
    CHECK(map.count(0x02000000) == 1);
    for (size_t key = 0x02000080; key < 0x02100000; key += 0x80) REQUIRE(map.find(key) == map.end());
    map.erase(map.find(0x02000000));
    CHECK(map.find(0x02000000) == map.end());
    CHECK(map.begin() == map.end());
}

TEST_CASE("target map: a value can be changed through what was found, as Jet2 does") {
    TargetMap<int> map;
    map[0x1000] = 1;
    auto from = map.find(0x1000);
    from->second = map[0x1000] = 5;
    CHECK(map.find(0x1000)->second == 5);
}

TEST_CASE("target map: the filter forgets a key that was erased") {
    // without it every target of a level would pass the filter for the rest of the run
    TargetMap<int> map;
    for (size_t key = 0x80; key < 0x80 * 2000; key += 0x80) map[key] = 1;
    CHECK(map.passed(0x80 * 5000));   // so many that every address passes
    for (size_t key = 0x80; key < 0x80 * 2000; key += 0x80) REQUIRE(map.erase(key) == 1);
    CHECK_FALSE(map.passed(0x80 * 5000));
    CHECK(map.erase(0x80) == 0);
}

TEST_CASE("target map: a dozen targets let few other addresses through to the lookup") {
    TargetMap<int> map;
    for (int i = 0; i < 12; i++) map[0x03000000u + i * 0x4B000u] = i;
    int through = 0;
    for (int i = 0; i < 4096; i++) through += map.passed(0x04000000u + i * 0x5580u);
    CHECK(through < 4096 / 6);   // 12 bits of 256 set: about 1 in 21
}

TEST_CASE("target map: the same answers as an unordered_map over random changes") {
    std::mt19937 random(20261223);
    TargetMap<int> map;
    std::unordered_map<size_t, int> plain;
    for (int i = 0; i < 40000; i++) {
        const size_t key = (random() % 300) * 0x1000;
        switch (random() % 6) {
            case 0: map[key] = i; plain[key] = i; break;
            case 1: REQUIRE(map.erase(key) == plain.erase(key)); break;
            default: {
                const auto found = map.find(key);
                const auto expected = plain.find(key);
                REQUIRE((found == map.end()) == (expected == plain.end()));
                if (expected != plain.end()) REQUIRE(found->second == expected->second);
                REQUIRE(map.count(key) == plain.count(key));
            }
        }
    }
    std::vector<size_t> keys, expected;
    for (auto & entry : map) keys.push_back(entry.first);
    for (auto & entry : plain) expected.push_back(entry.first);
    std::sort(keys.begin(), keys.end());
    std::sort(expected.begin(), expected.end());
    CHECK(keys == expected);
}
