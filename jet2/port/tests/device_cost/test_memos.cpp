#include "doctest.h"

#include <stdint.h>
#include <unordered_map>

#include "constants_memo.h"
#include "recent.h"

using jet2::device::CopiedRegisters;
using jet2::device::Recent;

TEST_CASE("registers are copied again only when the state, the mode or a larger count asks for it") {
    CopiedRegisters copied;
    CHECK(copied.stale(1, 96, 0));
    CHECK_FALSE(copied.stale(1, 96, 0));
    CHECK_FALSE(copied.stale(1, 40, 0));    // the first 40 of the 96 are still there
    CHECK_FALSE(copied.stale(1, 96, 0));    // and the smaller draw did not forget the other 56
    CHECK(copied.stale(1, 97, 0));
    CHECK(copied.stale(2, 40, 0));          // the state changed
    CHECK(copied.stale(2, 96, 0));          // only 40 are of this state
    CHECK(copied.stale(2, 96, 0x10));       // the mode decides what registers 58 and 59 hold
    CHECK_FALSE(copied.stale(2, 96, 0x10));
}

struct ChainedHash {
    size_t operator()(int) const { return 7; }   // every key in one bucket, and one slot of the cache
};

TEST_CASE("the cache in front of a map gives the map's own entries") {
    std::unordered_map<int, int, ChainedHash> map;
    Recent<decltype(map), 8> recent;
    int & one = recent.of(map, 1, 3);
    CHECK(one == 0);                        // made, as operator[] makes it
    one = 10;
    CHECK(&recent.of(map, 1, 3) == &map[1]);
    recent.of(map, 2, 3) = 20;              // the same slot, another key
    CHECK(recent.of(map, 1, 3) == 10);
    CHECK(recent.of(map, 2, 3) == 20);
    CHECK(map.size() == 2);
}

TEST_CASE("an entry's address outlives the map's growth, and forgetting lets it be erased") {
    std::unordered_map<int, int> map;
    Recent<decltype(map), 4> recent;
    int * one = &recent.of(map, 1, 1);
    for (int i = 100; i < 1100; i++) map[i] = i;   // rehashed several times
    CHECK(&recent.of(map, 1, 1) == one);
    recent.forget();
    map.erase(1);
    CHECK(recent.of(map, 1, 1) == 0);
    CHECK(map.count(1) == 1);
}
