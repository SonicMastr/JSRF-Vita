// The progress object's save files (spec M12 §3, game/src/progress/save.cpp): the scrambling 0x0003AB60 writes and
// 0x0003A920 undoes, with a header of bit counts, byte rotations and two permutations.
#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

#include "progress_fixture.h"
#include "rng.h"

namespace pg = game::progress;
using test_support::ProgressFixture;

namespace {

constexpr xmem::GuestAddr kRngState = 0x0022E58C;

uint32_t popcount(uint32_t v) {
    uint32_t n = 0;
    for (; v != 0; v >>= 1) n += v & 1;
    return n;
}

pg::SaveHeader& header(ProgressFixture& f) {
    return f.at<pg::SaveHeader>(ProgressFixture::kFile);
}
uint8_t* scrambled(ProgressFixture& f) {
    return f.file() + sizeof(pg::SaveHeader);
}

// An identity header (no rotation, both orders 0-7) and the bit counts of the scrambled bytes as they are.
void plain_header(ProgressFixture& f) {
    pg::SaveHeader& h = header(f);
    std::memset(&h, 0, sizeof h);
    for (uint8_t i = 0; i < 8; ++i) h.byte_order[i] = h.bit_order[i] = i;
}
void count_bits(ProgressFixture& f) {
    pg::SaveHeader& h = header(f);
    for (uint32_t& c : h.bit_counts) c = 0;
    for (uint32_t i = 0; i < pg::kScrambledBytes; ++i) h.bit_counts[i & 7] += popcount(scrambled(f)[i]);
}

uint8_t* block(ProgressFixture& f) {
    return reinterpret_cast<uint8_t*>(f.self()) + pg::kSaveBlock;
}

}  // namespace

TEST_CASE("progress: load_save with a plain header copies the bytes, then the spot-map rows from the block") {
    ProgressFixture f;
    plain_header(f);
    for (uint32_t i = 0; i < pg::kScrambledBytes; ++i) scrambled(f)[i] = uint8_t(i * 7 + 3);
    count_bits(f);
    f.progress().backup[0] = 0xEE;
    CHECK(pg::load_save(f.self(), f.file()) == 0u);
    for (uint32_t i = 0; i < pg::kScrambledBytes; ++i) {
        if (f.scratch()[i] != uint8_t(i * 7 + 3)) FAIL("scratch byte ", i);
        if (i < pg::kSaveBlockBytes && block(f)[i] != uint8_t(i * 7 + 3)) FAIL("block byte ", i);
    }
    CHECK(f.progress().backup[0] == 0xEE);   // the 8 bytes past the block reach the scratch only
    for (uint32_t c = 0; c < 5; ++c) {
        CHECK(f.progress().spot_map[0][0][c] == f.progress().saved_spot_map[c]);
        CHECK(f.progress().spot_map_values[0][0][c] == f.progress().saved_spot_map_values[c]);
    }
    CHECK(f.progress().spot_map[0][1][0] == 0u);   // only the first row
}

TEST_CASE("progress: load_save undoes a byte's place in its group of 8, its rotation and its bit order") {
    ProgressFixture f;
    plain_header(f);
    pg::SaveHeader& h = header(f);
    h.byte_order[0] = 1;   // file byte 0 goes to block byte 1 and file byte 1 to byte 0
    h.byte_order[1] = 0;
    for (uint8_t i = 0; i < 8; ++i) h.bit_order[i] = uint8_t(7 - i);   // bits reversed
    // A rotation is chosen by the destination's index & 31.
    h.rotations[1] = 1;      // right by 1
    h.rotations[0] = -1;     // left by 1
    h.rotations[2] = -128;   // |-128| & 7 = 0
    h.rotations[3] = 9;      // right by 9 & 7 = 1
    scrambled(f)[0] = 0x03;   // to byte 1: rotated right, 0x81, reversed, 0x81
    scrambled(f)[1] = 0x03;   // to byte 0: rotated left, 0x06, reversed, 0x60
    scrambled(f)[2] = 0x01;   // 0x01, reversed, 0x80
    scrambled(f)[3] = 0x01;   // rotated right, 0x80, reversed, 0x01
    scrambled(f)[4] = 0x10;   // reversed, 0x08
    count_bits(f);
    CHECK(h.bit_counts[0] == 2u);
    CHECK(pg::load_save(f.self(), f.file()) == 0u);
    CHECK(block(f)[0] == 0x60);
    CHECK(block(f)[1] == 0x81);
    CHECK(block(f)[2] == 0x80);
    CHECK(block(f)[3] == 0x01);
    CHECK(block(f)[4] == 0x08);
    CHECK(block(f)[5] == 0x00);
    // The rotations repeat every 32 destinations: file byte 32 goes to byte 33, which uses rotations[1].
    scrambled(f)[32] = 0x02;
    count_bits(f);
    CHECK(pg::load_save(f.self(), f.file()) == 0u);
    CHECK(block(f)[33] == 0x80);   // rotated right, 0x01, reversed, 0x80
}

TEST_CASE("progress: load_save's bit orders and destinations past the scratch are taken as the original's shifts") {
    ProgressFixture f;
    plain_header(f);
    pg::SaveHeader& h = header(f);
    h.bit_order[0] = 8;    // bit 0 comes from bit 8 of the byte: always 0
    h.bit_order[1] = 32;   // SHR by 32 is SHR by 0: bit 1 comes from bit 0
    h.byte_order[7] = 8;   // byte 7 of a group goes to the next group's byte 0: past the scratch for the last group
    scrambled(f)[5] = 0x01;
    scrambled(f)[pg::kScrambledBytes - 1] = 0x01;
    count_bits(f);
    f.at<uint8_t>(pg::kSaveScratch + pg::kScrambledBytes) = 0x5A;
    CHECK(pg::load_save(f.self(), f.file()) == 0u);
    CHECK(block(f)[5] == 0x02);
    CHECK(f.at<uint8_t>(pg::kSaveScratch + pg::kScrambledBytes) == 0x5A);   // not written
}

TEST_CASE("progress: load_save refuses a file whose bit counts differ, after decoding it into the scratch") {
    ProgressFixture f;
    plain_header(f);
    scrambled(f)[9] = 0xFF;
    count_bits(f);
    header(f).bit_counts[1] += 1;
    f.progress().counter = 0x1234;
    f.progress().spot_map[0][0][0] = 0x99;
    CHECK(pg::load_save(f.self(), f.file()) == 1u);
    CHECK(f.scratch()[9] == 0xFF);
    CHECK(f.progress().counter == 0x1234u);
    CHECK(f.progress().spot_map[0][0][0] == 0x99u);
}

TEST_CASE("progress: write_save draws the header from the RNG, saves the spot-map rows, and load_save reads it back") {
    ProgressFixture f;
    for (uint32_t i = 0; i < pg::kSaveBlockBytes; ++i) block(f)[i] = uint8_t(i * 13 + i / 256);
    for (uint32_t i = 0; i < 8; ++i) f.progress().backup[i] = uint8_t(0xC0 + i);
    for (uint32_t c = 0; c < 5; ++c) {
        f.progress().spot_map[0][0][c] = 0x100 + c;
        f.progress().spot_map_values[0][0][c] = 0x200 + c;
    }
    f.at<uint32_t>(kRngState) = 12345;
    pg::write_save(f.self(), f.file());
    CHECK(f.progress().saved_spot_map[4] == 0x104u);
    CHECK(f.progress().saved_spot_map_values[0] == 0x200u);

    // The header: 32 rotations (an RNG value's low byte each), then two shuffles of 0-7 (swap i with (r >> 8) & 7).
    f.at<uint32_t>(kRngState) = 12345;
    const pg::SaveHeader& h = header(f);
    for (uint32_t i = 0; i < 32; ++i) CHECK(h.rotations[i] == int8_t(uint8_t(game::rng_next15())));
    for (const uint8_t* order : {h.byte_order, h.bit_order}) {
        uint8_t want[8] = {0, 1, 2, 3, 4, 5, 6, 7};
        for (uint32_t i = 0; i < 8; ++i) std::swap(want[i], want[(game::rng_next15() >> 8) & 7]);
        CHECK(std::memcmp(order, want, 8) == 0);
    }
    const uint32_t state_after = f.at<uint32_t>(kRngState);
    std::vector<uint32_t> counts(8, 0);
    for (uint32_t i = 0; i < pg::kScrambledBytes; ++i) counts[i & 7] += popcount(scrambled(f)[i]);
    for (uint32_t i = 0; i < 8; ++i) CHECK(h.bit_counts[i] == counts[i]);

    // Back into a cleared object.
    const std::vector<uint8_t> saved(block(f), block(f) + pg::kSaveBlockBytes);
    std::memset(f.self(), 0, sizeof(pg::Progress));
    CHECK(pg::load_save(f.self(), f.file()) == 0u);
    CHECK(std::memcmp(block(f), saved.data(), saved.size()) == 0);
    for (uint32_t i = 0; i < 8; ++i) CHECK(f.scratch()[pg::kSaveBlockBytes + i] == 0xC0 + i);   // the backup's bytes
    CHECK(f.progress().spot_map[0][0][3] == 0x103u);
    CHECK(f.progress().spot_map_values[0][0][1] == 0x201u);
    CHECK(f.at<uint32_t>(kRngState) == state_after);   // load_save draws nothing
}

TEST_CASE("progress: write_save's scrambling, worked by hand for one draw of the RNG") {
    ProgressFixture f;
    f.at<uint32_t>(kRngState) = 0;
    pg::write_save(f.self(), f.file());   // an all-zero block scrambles to zeros whatever the header
    for (uint32_t i = 0; i < pg::kScrambledBytes; ++i)
        if (scrambled(f)[i] != 0) FAIL("byte ", i);
    for (uint32_t c : header(f).bit_counts) CHECK(c == 0u);
    // A single set bit lands where the header says: its byte at byte_order, its bit at bit_order, then rotated.
    const pg::SaveHeader h = header(f);
    block(f)[0] = 0x01;
    f.at<uint32_t>(kRngState) = 0;
    pg::write_save(f.self(), f.file());
    uint32_t file_byte = 0;
    for (uint32_t i = 0; i < 8; ++i)
        if (h.byte_order[i] == 0) file_byte = i;
    const int32_t r = h.rotations[0];
    const uint32_t s = uint32_t(r < 0 ? -r : r) & 7;
    const uint32_t bit = h.bit_order[0];   // where bit 0 goes, before the rotation
    const uint32_t rotated = r >= 0 ? (bit + s) % 8 : (bit + 8 - s) % 8;   // encoding rotates left for r >= 0
    CHECK(scrambled(f)[file_byte] == uint8_t(1u << rotated));
    CHECK(header(f).bit_counts[file_byte] == 1u);
}
