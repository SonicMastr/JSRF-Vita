#include "doctest.h"

#include <stdint.h>
#include <unordered_map>

#include "constants_memo.h"
#include "recent.h"

using jet2::device::CopiedRegisters;
using jet2::device::Recent;

namespace {

// What Prepare does with the answer, on stand-ins for s_constants and s_programConstants.c: 192 rows of one float.
struct Registers {
    float game[192] = {};     // s_constants
    float program[192] = {};  // s_programConstants.c
    CopiedRegisters copied;
    uint32_t rows_copied = 0;

    void set(uint32_t first, uint32_t count, float value) {
        for (uint32_t row = first; row < first + count; row++) game[row] = value + static_cast<float>(row);
        copied.written(first, count);
    }
    // A programmed draw whose program has `count` registers. True when the program's rows are the game's after it.
    bool draw(uint32_t count, uint32_t mode = 0) {
        const CopiedRegisters::Rows rows = copied.stale(count, mode);
        for (uint32_t row = rows.first; row < rows.first + rows.count; row++) program[row] = game[row];
        rows_copied += rows.count;
        for (uint32_t row = 0; row < count; row++)
            if (program[row] != game[row]) return false;
        return true;
    }
};

}  // namespace

TEST_CASE("a draw copies the registers written since the last copy, and no others") {
    Registers r;
    r.set(0, 192, 1.0f);
    CHECK(r.draw(96));
    CHECK(r.rows_copied == 96);          // the first draw: all its program has
    CHECK(r.draw(96));
    CHECK(r.rows_copied == 96);          // nothing was written: nothing is copied
    r.set(40, 4, 2.0f);                  // a matrix
    CHECK(r.draw(96));
    CHECK(r.rows_copied == 100);         // its four rows
    CHECK(r.draw(40));
    CHECK(r.rows_copied == 100);         // a smaller program after it finds its rows there
}

TEST_CASE("rows written past a draw's program stay written for the next larger one") {
    Registers r;
    r.set(0, 192, 1.0f);
    CHECK(r.draw(120));
    r.set(30, 2, 3.0f);
    r.set(100, 4, 3.0f);                 // written rows 30..103, as one span
    CHECK(r.draw(64));                   // copies 30..63
    CHECK(r.rows_copied == 120 + 34);
    CHECK(r.draw(64));
    CHECK(r.rows_copied == 120 + 34);    // and not again
    CHECK(r.draw(120));                  // the rest of the span: 64..103
    CHECK(r.rows_copied == 120 + 34 + 40);
    CHECK(r.draw(120));
    CHECK(r.rows_copied == 120 + 34 + 40);
}

TEST_CASE("a larger program or another constant mode copies everything the program has") {
    Registers r;
    r.set(0, 192, 1.0f);
    CHECK(r.draw(96));
    CHECK(r.draw(97));                   // row 96 was never copied
    CHECK(r.rows_copied == 96 + 97);
    r.set(10, 1, 4.0f);
    CHECK(r.draw(60, 0x10));             // the mode decides what rows 58 and 59 hold: all 60 again
    CHECK(r.rows_copied == 96 + 97 + 60);
    CHECK(r.draw(60, 0x10));
    CHECK(r.rows_copied == 96 + 97 + 60);
    CHECK(r.draw(97, 0x10));             // only 60 rows are of this mode
    CHECK(r.rows_copied == 96 + 97 + 60 + 97);
}

TEST_CASE("a write of no rows and a program of no registers copy nothing") {
    Registers r;
    r.copied.written(5, 0);
    CHECK(r.draw(0));
    CHECK(r.rows_copied == 0);
    r.set(5, 1, 1.0f);
    CHECK(r.draw(0));
    CHECK(r.rows_copied == 0);
    CHECK(r.draw(8));                    // the first draw with registers
    CHECK(r.rows_copied == 8);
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

TEST_CASE("one entry can be forgotten by its hash") {
    std::unordered_map<int, int> map;
    Recent<decltype(map), 4> recent;
    recent.of(map, 1, 1) = 10;
    int * two = &(recent.of(map, 2, 2) = 20);
    recent.forget(5);   // the slot of hash 1
    map.erase(1);
    CHECK(recent.of(map, 1, 1) == 0);
    CHECK(&recent.of(map, 2, 2) == two);
}
