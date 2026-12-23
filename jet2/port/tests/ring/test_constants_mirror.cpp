// The vertex constants' mirror (constants_mirror.h): what diff() sends and what apply() makes of it, block after block.
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <random>
#include <utility>
#include <vector>

#include "constants_mirror.h"
#include "doctest.h"

using jet2::gxm::ConstantsMirror;
using jet2::gxm::RowRun;

namespace {

using Bytes = std::vector<uint8_t>;
// A run of rows: its first row and how many.
using Runs = std::vector<std::pair<uint32_t, uint32_t>>;

Bytes pattern(size_t bytes, uint8_t seed) {
    Bytes out(bytes);
    for (size_t i = 0; i < bytes; i++) out[i] = static_cast<uint8_t>(seed + i * 7 + (i >> 8));
    return out;
}

// The rows that must travel when `block` follows `before`: those not wholly inside `before`, and those that differ.
Runs rows_to_send(const Bytes& before, const Bytes& block) {
    Runs runs;
    for (uint32_t row = 0; row * 16 < block.size(); row++) {
        const size_t at = row * 16, end = std::min(at + 16, block.size());
        if (end <= before.size() && std::memcmp(before.data() + at, block.data() + at, end - at) == 0) continue;
        if (!runs.empty() && runs.back().first + runs.back().second == row) runs.back().second++;
        else runs.emplace_back(row, 1);
    }
    return runs;
}

// The runs written for a block of `block_bytes` bytes, read back.
Runs runs_of(const Bytes& written, uint32_t block_bytes) {
    Runs runs;
    size_t at = 0;
    while (written.size() - at >= sizeof(RowRun)) {
        RowRun run;
        std::memcpy(&run, written.data() + at, sizeof run);
        const size_t length = std::min<size_t>(run.count * 16u, block_bytes - run.first * 16u);
        runs.emplace_back(run.first, run.count);
        at += sizeof run + length;
    }
    return runs;
}

// The two sides of the ring: `send` compares, `receive` applies what was written.
struct Pair {
    ConstantsMirror sender{64}, receiver{64};
    Bytes before;  // the block sent last
    uint32_t rows_sent = 0;

    // Sends `block`, checks the runs name exactly the rows that must travel and that the receiver then holds the block.
    Runs send(const Bytes& block) {
        const uint32_t bytes = static_cast<uint32_t>(block.size());
        const uint32_t room = ConstantsMirror::runs_room(bytes);
        Bytes written(room + 16, 0xAA);
        const ConstantsMirror::Diff diff = sender.diff(block.data(), bytes, written.data());
        CHECK(diff.bytes <= room);
        for (size_t i = room; i < written.size(); i++) CHECK(written[i] == 0xAA);
        written.resize(diff.bytes);
        const Runs runs = runs_of(written, bytes);
        CHECK(runs == rows_to_send(before, block));
        uint32_t rows = 0;
        for (const auto& run : runs) rows += run.second;
        CHECK(diff.rows == rows);
        // a record's tail is rounded up to 4: apply() must not read what lies past the last run
        written.resize((written.size() + 3) & ~size_t{3}, 0xAA);
        receiver.apply(written.data(), static_cast<uint32_t>(written.size()), bytes);
        CHECK(sender.size() == bytes);
        CHECK(receiver.size() == bytes);
        CHECK(Bytes(sender.data(), sender.data() + sender.size()) == block);
        CHECK(Bytes(receiver.data(), receiver.data() + receiver.size()) == block);
        before = block;
        rows_sent = diff.rows;
        return runs;
    }
};

}  // namespace

TEST_CASE("mirror: the first block travels whole, and the same block again not at all") {
    Pair pair;
    const Bytes block = pattern(336, 1);
    CHECK(pair.send(block) == Runs{{0, 21}});
    CHECK(pair.send(block) == Runs{});
}

TEST_CASE("mirror: one changed row is one run") {
    Pair pair;
    Bytes block = pattern(512, 2);
    pair.send(block);
    block[5 * 16 + 9] ^= 1;
    CHECK(pair.send(block) == Runs{{5, 1}});
}

TEST_CASE("mirror: the first and the last row changed are two runs, neighbours are one") {
    Pair pair;
    Bytes block = pattern(512, 3);
    pair.send(block);
    block.front() ^= 1;
    block.back() ^= 1;
    CHECK(pair.send(block) == Runs{{0, 1}, {31, 1}});
    block[3 * 16] ^= 1;
    block[4 * 16] ^= 1;
    block[6 * 16] ^= 1;
    CHECK(pair.send(block) == Runs{{3, 2}, {6, 1}});
}

TEST_CASE("mirror: every row changed is one run of them all") {
    Pair pair;
    pair.send(pattern(3392, 4));  // a header of 320 bytes and 192 rows
    CHECK(pair.send(pattern(3392, 5)) == Runs{{0, 212}});
}

TEST_CASE("mirror: a longer block after a shorter one, and the reverse") {
    Pair pair;
    const Bytes long_block = pattern(512, 6);
    const Bytes short_block(long_block.begin(), long_block.begin() + 160);
    pair.send(short_block);
    CHECK(pair.send(long_block) == Runs{{10, 22}});  // the rows the shorter one did not have
    CHECK(pair.send(short_block) == Runs{});         // all it has is already held
    CHECK(pair.send(long_block) == Runs{{10, 22}});  // the rest was dropped with the shorter block
}

TEST_CASE("mirror: a size that is not a multiple of 16") {
    Pair pair;
    Bytes block = pattern(340, 7);  // 21 rows and 4 bytes
    CHECK(pair.send(block) == Runs{{0, 22}});
    CHECK(pair.send(block) == Runs{});
    block[339] ^= 1;
    CHECK(pair.send(block) == Runs{{21, 1}});
    block[320] ^= 1;
    block[0] ^= 1;
    CHECK(pair.send(block) == Runs{{0, 1}, {20, 1}});
    block.resize(8);  // shorter than a row, inside what is held
    CHECK(pair.send(block) == Runs{});
    block.resize(12, 0x11);  // past what is held: the row travels though its first 8 bytes are the same
    CHECK(pair.send(block) == Runs{{0, 1}});
    block.resize(400, 0x22);
    CHECK(pair.send(block) == Runs{{0, 25}});  // row 0 is cut off by the 12 bytes held
}

// A compare ends in a move from a NEON register to a core one, which is what it costs on the Cortex-A9: rows that both
// blocks hold are compared four at a time, and one by one only where the four differ.
TEST_CASE("mirror: four rows a compare, and the rows of a group that differs one by one") {
    ConstantsMirror mirror(64);
    Bytes block = pattern(16 * 16, 11), written(ConstantsMirror::runs_room(16 * 16));
    const auto compares = [&] {
        return mirror.diff(block.data(), static_cast<uint32_t>(block.size()), written.data()).compares;
    };
    CHECK(compares() == 0);      // nothing held: every row travels unseen
    CHECK(compares() == 4);      // 16 rows held and the same: four groups
    block[9 * 16 + 3] ^= 4;
    CHECK(compares() == 4 + 4);  // the third group differs: its four rows
    block[0] ^= 1;
    block[15 * 16 + 15] ^= 1;
    CHECK(compares() == 4 + 8);
    block.resize(18 * 16 + 5);   // 16 rows held: four groups, and three rows that travel unseen
    CHECK(compares() == 4);
    CHECK(compares() == 4 + 3);  // 19 rows held, the last one short: four groups, two whole rows and the short one
    block.resize(3 * 16);
    CHECK(compares() == 3);      // fewer than four rows: one by one
}

TEST_CASE("mirror: every pair of rows changed, at every length around the groups of four") {
    for (uint32_t bytes = 1; bytes <= 9 * 16 + 1; bytes += bytes % 16 == 1 ? 14 : 1) {  // 1, 15, 16, 17, 31, 32, 33, ...
        CAPTURE(bytes);
        const uint32_t rows = (bytes + 15) / 16;
        for (uint32_t first = 0; first < rows; first++)
            for (uint32_t second = first; second < rows; second++) {
                CAPTURE(first);
                CAPTURE(second);
                Pair pair;
                Bytes block = pattern(bytes, 12);
                pair.send(block);
                block[first * 16] ^= 0x10;
                if (second != first) block[std::min(second * 16 + 15, bytes - 1)] ^= 0x01;
                pair.send(block);  // checks the runs against rows_to_send, and both mirrors against the block
            }
    }
}

TEST_CASE("mirror: an empty block") {
    Pair pair;
    pair.send(pattern(336, 8));
    CHECK(pair.send(Bytes{}) == Runs{});
    CHECK(pair.send(pattern(336, 8)) == Runs{{0, 21}});
}

TEST_CASE("mirror: hundreds of blocks at random, both sides stay equal to what was sent") {
    Pair pair;
    std::mt19937 random(20261223);
    const auto below = [&](uint32_t n) { return static_cast<uint32_t>(random() % n); };
    Bytes block = pattern(400, 9);
    uint32_t sent_rows = 0, total_rows = 0;
    for (int i = 0; i < 400; i++) {
        CAPTURE(i);
        const uint32_t kind = below(10);
        if (kind == 0) block.resize(below(3400), static_cast<uint8_t>(below(256)));  // another size
        else if (kind == 1) block = pattern(block.size(), static_cast<uint8_t>(below(256)));
        else if (kind != 2)  // some bytes of some rows; kind 2: the same block again
            for (uint32_t changes = below(6) + 1; changes != 0 && !block.empty(); changes--)
                block[below(static_cast<uint32_t>(block.size()))] ^= static_cast<uint8_t>(1u << below(8));
        pair.send(block);
        sent_rows += pair.rows_sent;
        total_rows += static_cast<uint32_t>((block.size() + 15) / 16);
    }
    CHECK(sent_rows < total_rows / 2);  // most rows stay where they are
}
