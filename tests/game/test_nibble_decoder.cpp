// Behavioral vectors for 0x00144F60; no original game bytes or translation belong in this file.
#include <doctest/doctest.h>

#include <array>
#include <cerrno>
#include <cfenv>
#include <cstdint>
#include <cstring>
#include <vector>

#include "guest_memory.h"
#include "media/nibble_decoder.h"

// An isolated local build can link the separately translated original from the user's own XBE. Main can run
// these public vectors without that private source; the report records how to reproduce the larger comparison.
#if defined(JSRF_NIBBLE_PRIVATE_ORACLE)
uint32_t nibble_private_original(xmem::GuestAddr, uint32_t, xmem::GuestAddr, xmem::GuestAddr,
                                 xmem::GuestAddr, xmem::GuestAddr, uint32_t, uint32_t);
#endif

namespace {

constexpr xmem::GuestAddr kLow = 0x001E0000;
constexpr uint32_t kComparedBytes = 0x3000;   // The private oracle uses a separate guest stack above these bytes.
constexpr xmem::GuestAddr kNibbleTable = 0x001E0918;   // Lookup at 0x001450E7 and 0x001450F9.
constexpr std::array<int32_t, 16> kSignedNibbles = {0, 1, 2, 3, 4, 5, 6, 7, -8, -7, -6, -5, -4, -3, -2, -1};

struct DecoderCase {
    test_support::GuestMemory memory{kLow, kLow + 0x6000};
    xmem::GuestAddr encoded = kLow + 0x1101;
    xmem::GuestAddr left_pcm = kLow + 0x1801;
    xmem::GuestAddr right_pcm = kLow + 0x1C03;
    xmem::GuestAddr left_history = kLow + 0x2301;
    xmem::GuestAddr right_history = kLow + 0x2323;
    uint32_t count = 2;
    uint32_t coefficient1 = 0;
    uint32_t coefficient2 = 0;

    DecoderCase() {
        std::memset(xmem::host<uint8_t>(kLow), 0xA5, kComparedBytes);
        memory.write(kNibbleTable, kSignedNibbles.data(), sizeof(kSignedNibbles));
        history(left_history, 0, 0);
        history(right_history, 0, 0);
        for (uint32_t pair = 0; pair < 4; ++pair) block(pair, 1, 1, 0, 0);
    }

    void word(xmem::GuestAddr address, int32_t value) {
        const uint16_t bits = static_cast<uint16_t>(value);
        memory.write(address, &bits, sizeof(bits));
    }
    int32_t word(xmem::GuestAddr address) const {
        uint16_t bits;
        std::memcpy(&bits, xmem::host<uint8_t>(address), sizeof(bits));
        return bits < 0x8000u ? int32_t(bits) : int32_t(bits) - 0x10000;
    }
    void history(xmem::GuestAddr address, int32_t newest, int32_t previous) {
        word(address, newest);
        word(address + 2, previous);
    }
    void byte(xmem::GuestAddr address, uint8_t value) { *xmem::host<uint8_t>(address) = value; }
    void block(uint32_t pair, uint16_t left_scale, uint16_t right_scale, uint8_t left, uint8_t right) {
        const xmem::GuestAddr start = encoded + pair * 36;
        for (uint32_t channel = 0; channel < 2; ++channel) {
            const uint16_t scale = (channel == 0 ? left_scale : right_scale) - uint16_t(1);
            byte(start + channel * 18, uint8_t(scale >> 8));
            byte(start + channel * 18 + 1, uint8_t(scale));
            std::memset(xmem::host<uint8_t>(start + channel * 18 + 2), channel == 0 ? left : right, 16);
        }
    }
    uint32_t run() {
        return game::media::decode_stereo_nibbles(encoded ? xmem::host<uint8_t>(encoded) : nullptr, count,
                                                  left_pcm ? xmem::host<uint8_t>(left_pcm) : nullptr,
                                                  xmem::host<uint8_t>(left_history),
                                                  right_pcm ? xmem::host<uint8_t>(right_pcm) : nullptr,
                                                  xmem::host<uint8_t>(right_history), coefficient1, coefficient2);
    }
    std::vector<uint8_t> snapshot() const {
        return {xmem::host<uint8_t>(kLow), xmem::host<uint8_t>(kLow + kComparedBytes)};
    }
    void canaries(const std::vector<uint8_t>& before, uint32_t pcm_bytes, bool histories) const {
        for (uint32_t offset = 0; offset < kComparedBytes; ++offset) {
            const xmem::GuestAddr address = kLow + offset;
            const auto inside = [address](xmem::GuestAddr start, uint32_t size) {
                return address >= start && address - start < size;
            };
            if (inside(left_pcm, pcm_bytes) || inside(right_pcm, pcm_bytes) ||
                (histories && (inside(left_history, 4) || inside(right_history, 4)))) continue;
            INFO("canary guest address ", address);
            REQUIRE(*xmem::host<uint8_t>(address) == before[offset]);
        }
    }

#if defined(JSRF_NIBBLE_PRIVATE_ORACLE)
    void compare_original() {
        const auto before = snapshot();
        const uint32_t expected = nibble_private_original(encoded, count, left_pcm, left_history, right_pcm,
                                                          right_history, coefficient1, coefficient2);
        const auto after_original = snapshot();
        memory.write(kLow, before.data(), before.size());
        REQUIRE(run() == expected);
        // Includes input, table, both histories, output tails and all canaries, so alias effects cannot hide.
        for (uint32_t offset = 0; offset < kComparedBytes; ++offset) {
            if (*xmem::host<uint8_t>(kLow + offset) != after_original[offset]) {
                INFO("first differing guest address ", kLow + offset);
                REQUIRE(*xmem::host<uint8_t>(kLow + offset) == after_original[offset]);
            }
        }
    }
#endif
};

}  // namespace

TEST_CASE("nibble decoder: all signed nibbles and big-endian scales produce ordered stereo words") {
    DecoderCase f;
    f.count = 3;   // One pair, but the return retains the odd count.
    f.block(0, 2, 3, 0, 0);
    f.history(f.left_history, 1234, -5678);
    f.history(f.right_history, -4321, 8765);
    for (uint32_t i = 0; i < 16; ++i) {
        f.byte(f.encoded + 2 + i, uint8_t(i * 17));
        f.byte(f.encoded + 20 + i, uint8_t((15 - i) * 17));
    }
    const auto before = f.snapshot();
    REQUIRE(f.run() == 3u);
    const int32_t left[] = {0, 2, 4, 6, 8, 10, 12, 14, -16, -14, -12, -10, -8, -6, -4, -2};
    const int32_t right[] = {-3, -6, -9, -12, -15, -18, -21, -24, 21, 18, 15, 12, 9, 6, 3, 0};
    for (uint32_t i = 0; i < 16; ++i) {
        CHECK(f.word(f.left_pcm + i * 4) == left[i]);
        CHECK(f.word(f.left_pcm + i * 4 + 2) == left[i]);
        CHECK(f.word(f.right_pcm + i * 4) == right[i]);
        CHECK(f.word(f.right_pcm + i * 4 + 2) == right[i]);
    }
    CHECK(f.word(f.left_history) == -2);
    CHECK(f.word(f.left_history + 2) == -2);
    CHECK(f.word(f.right_history) == 0);
    CHECK(f.word(f.right_history + 2) == 0);
    f.canaries(before, 64, true);
}

TEST_CASE("nibble decoder: signed prediction floors negatives and narrows both coefficient words") {
    DecoderCase f;
    f.coefficient1 = 0xABCD0800;
    f.coefficient2 = 0x98760800;
    f.history(f.left_history, 4, 0);
    f.history(f.right_history, -4, 0);
    REQUIRE(f.run() == 2u);
    const int32_t left_prefix[] = {2, 3, 2};
    const int32_t right_prefix[] = {-2, -3, -3};
    for (uint32_t i = 0; i < 32; ++i) {
        CHECK(f.word(f.left_pcm + i * 2) == (i < 3 ? left_prefix[i] : 2));
        CHECK(f.word(f.right_pcm + i * 2) == (i < 3 ? right_prefix[i] : -3));
    }
    CHECK(f.word(f.left_history) == 2);
    CHECK(f.word(f.left_history + 2) == 2);
    CHECK(f.word(f.right_history) == -3);
    CHECK(f.word(f.right_history + 2) == -3);
}

TEST_CASE("nibble decoder: low-dword predictor addition wraps before the arithmetic shift and clamp") {
    DecoderCase f;
    f.coefficient1 = 0xFFFF8000;
    f.coefficient2 = 0x12348000;
    f.history(f.left_history, -32768, -32768);
    f.history(f.right_history, -32768, -32768);
    // (-32768 * -32768) twice wraps to 0x80000000, SAR 12 is -524288, then clamps to -32768.
    REQUIRE(f.run() == 2u);
    for (uint32_t i = 0; i < 32; ++i) {
        CHECK(f.word(f.left_pcm + i * 2) == -32768);
        CHECK(f.word(f.right_pcm + i * 2) == -32768);
    }
    CHECK(f.word(f.left_history) == -32768);
    CHECK(f.word(f.right_history) == -32768);
}

TEST_CASE("nibble decoder: scale mask, positive and negative saturation, and distinct high and low nibbles") {
    DecoderCase f;
    f.block(0, 8192, 8192, 0x78, 0x8F);
    // Header bits 13 and 14 are ignored; bit 15 alone is the marker (0x00144FBB-0x00144FC8).
    f.byte(f.encoded, 0x7F);
    f.byte(f.encoded + 18, 0x7F);
    REQUIRE(f.run() == 2u);
    for (uint32_t i = 0; i < 16; ++i) {
        CHECK(f.word(f.left_pcm + i * 4) == 32767);
        CHECK(f.word(f.left_pcm + i * 4 + 2) == -32768);
        CHECK(f.word(f.right_pcm + i * 4) == -32768);
        CHECK(f.word(f.right_pcm + i * 4 + 2) == -8192);
    }
    CHECK(f.word(f.left_history) == -32768);
    CHECK(f.word(f.left_history + 2) == 32767);
    CHECK(f.word(f.right_history) == -8192);
    CHECK(f.word(f.right_history + 2) == -32768);
}

TEST_CASE("nibble decoder: nonpositive and one-block counts flush overlapping histories in original order") {
    for (const uint32_t count : {0u, 1u, 0xFFFFFFFFu, 0xFFFFFFFEu, 0x80000000u, 0x80000001u}) {
        DecoderCase f;
        f.count = count;
        f.right_history = f.left_history + 1;   // Partially overlap at an unaligned byte boundary.
        const uint8_t history[] = {0x11, 0x22, 0x33, 0x44, 0x55};
        f.memory.write(f.left_history, history, sizeof(history));
        f.encoded = 0;   // No encoded or PCM memory access is permitted on this path.
        f.left_pcm = 0;
        f.right_pcm = 0;
        const auto before = f.snapshot();
        REQUIRE(f.run() == count);
        CHECK(f.snapshot() == before);
    }
}

TEST_CASE("nibble decoder: markers in either channel keep earlier PCM and never flush histories") {
    for (uint32_t channel = 0; channel < 2; ++channel) {
        for (uint32_t marker_pair = 0; marker_pair < 3; ++marker_pair) {
            DecoderCase f;
            f.count = 7;
            f.history(f.left_history, 1111, -2222);
            f.history(f.right_history, -3333, 4444);
            for (uint32_t pair = 0; pair < 3; ++pair) f.block(pair, 1, 1, 0x12, 0xFE);
            f.byte(f.encoded + marker_pair * 36 + channel * 18, 0x80);
            const auto before = f.snapshot();
            REQUIRE(f.run() == marker_pair * 2);
            for (uint32_t i = 0; i < marker_pair * 32; ++i) {
                CHECK(f.word(f.left_pcm + i * 2) == (i % 2 == 0 ? 1 : 2));
                CHECK(f.word(f.right_pcm + i * 2) == (i % 2 == 0 ? -1 : -2));
            }
            CHECK(f.word(f.left_history) == 1111);
            CHECK(f.word(f.left_history + 2) == -2222);
            CHECK(f.word(f.right_history) == -3333);
            CHECK(f.word(f.right_history + 2) == 4444);
            f.canaries(before, marker_pair * 64, false);
        }
    }
}

TEST_CASE("nibble decoder: overlapping PCM and histories retain the left-right store ordering") {
    DecoderCase f;
    f.right_pcm = f.left_pcm;
    f.right_history = f.left_history;
    f.block(0, 1, 1, 0x12, 0x34);
    REQUIRE(f.run() == 2u);
    for (uint32_t i = 0; i < 32; ++i) CHECK(f.word(f.left_pcm + i * 2) == (i % 2 == 0 ? 3 : 4));
    CHECK(f.word(f.left_history) == 4);
    CHECK(f.word(f.left_history + 2) == 3);
}

TEST_CASE("nibble decoder: partial history overlap observes the final word stores byte for byte") {
    DecoderCase f;
    f.right_history = f.left_history + 1;
    f.block(0, 1, 1, 0x12, 0xFE);
    REQUIRE(f.run() == 2u);
    const uint8_t expected[] = {0x02, 0xFE, 0xFF, 0xFF, 0xFF};
    CHECK(std::memcmp(xmem::host<uint8_t>(f.left_history), expected, sizeof(expected)) == 0);
}

TEST_CASE("nibble decoder: a late marker leaves PCM writes visible through aliased history buffers") {
    for (uint32_t channel = 0; channel < 2; ++channel) {
        DecoderCase f;
        f.left_history = f.left_pcm;
        f.right_history = f.right_pcm;
        f.count = 6;
        f.block(0, 1, 1, 0x12, 0xFE);
        f.byte(f.encoded + 36 + channel * 18, 0x80);
        REQUIRE(f.run() == 2u);
        // A history flush would replace these with newest, previous: 2,1 and -2,-1.
        CHECK(f.word(f.left_history) == 1);
        CHECK(f.word(f.left_history + 2) == 2);
        CHECK(f.word(f.right_history) == -1);
        CHECK(f.word(f.right_history + 2) == -2);
    }
}

TEST_CASE("nibble decoder: overwriting input affects later byte loads but preserves the loaded nibble pair") {
    DecoderCase f;
    f.left_pcm = f.encoded + 3;   // First word replaces the next two input bytes.
    f.block(0, 1, 1, 0x12, 0x34);
    REQUIRE(f.run() == 2u);
    // Loaded 0x12 emits 1 then 2, even though its output changes future bytes to 0x01, then 0x00.
    CHECK(f.word(f.left_pcm) == 1);
    CHECK(f.word(f.left_pcm + 2) == 2);
    CHECK(f.word(f.left_pcm + 4) == 0);
    CHECK(f.word(f.left_pcm + 6) == 1);
    CHECK(f.word(f.left_pcm + 8) == 0);
    CHECK(f.word(f.left_pcm + 10) == 0);
}

TEST_CASE("nibble decoder: low nibble table is read after high PCM stores and multiplication keeps low bits") {
    DecoderCase f;
    f.left_pcm = kNibbleTable + 4;   // High sample overwrites the low word of table entry 1 before it is read.
    f.block(0, 1, 1, 0x21, 0);
    REQUIRE(f.run() == 2u);
    CHECK(f.word(f.left_pcm) == 2);
    CHECK(f.word(f.left_pcm + 2) == 2);   // The low nibble 1 reads the newly written table entry 2.

    DecoderCase wrap;
    wrap.block(0, 8192, 8192, 0x01, 0x01);
    const uint32_t table_entry = 0x20000001u;   // 0x20000001 * 8192 wraps to 8192.
    wrap.memory.write(kNibbleTable + 4, &table_entry, sizeof(table_entry));
    REQUIRE(wrap.run() == 2u);
    CHECK(wrap.word(wrap.left_pcm + 2) == 8192);
    CHECK(wrap.word(wrap.right_pcm + 2) == 8192);
}

TEST_CASE("nibble decoder: scaled low nibble addition wraps before signed saturation") {
    DecoderCase f;
    f.coefficient1 = 4096;
    f.block(0, 1, 1, 0x11, 0x11);
    const uint32_t table_entry = 0x7FFFFFFFu;
    f.memory.write(kNibbleTable + 4, &table_entry, sizeof(table_entry));
    REQUIRE(f.run() == 2u);
    CHECK(f.word(f.left_pcm) == 1);
    CHECK(f.word(f.right_pcm) == 1);
    // Predictor 1 plus 0x7FFFFFFF becomes 0x80000000 and clamps to the negative limit.
    CHECK(f.word(f.left_pcm + 2) == -32768);
    CHECK(f.word(f.right_pcm + 2) == -32768);
}

TEST_CASE("nibble decoder: an integer decode preserves host floating-point state and errno on all exits") {
    for (uint32_t path = 0; path < 3; ++path) {
        DecoderCase f;
        if (path == 1) f.byte(f.encoded + 18, 0x80);
        if (path == 2) f.count = 0;
        std::fenv_t saved;
        REQUIRE(std::fegetenv(&saved) == 0);
        REQUIRE(std::fesetround(FE_DOWNWARD) == 0);
        std::feclearexcept(FE_ALL_EXCEPT);
        std::feraiseexcept(FE_INVALID | FE_DIVBYZERO);
        const int exceptions = std::fetestexcept(FE_ALL_EXCEPT);
        const int rounding = std::fegetround();
        errno = EDOM;
        const uint32_t result = f.run();
        const int after_errno = errno;
        const int after_exceptions = std::fetestexcept(FE_ALL_EXCEPT);
        const int after_rounding = std::fegetround();
        std::fesetenv(&saved);
        CHECK(result == (path == 0 ? 2u : 0u));
        CHECK(after_errno == EDOM);
        CHECK(after_exceptions == exceptions);
        CHECK(after_rounding == rounding);
    }
}

#if defined(JSRF_NIBBLE_PRIVATE_ORACLE)
TEST_CASE("nibble decoder: private original comparison covers bytes, coefficients, counts and marker positions") {
    uint32_t random = 0x8642B19Fu;
    const auto next = [&random]() {
        random = random * 1664525u + 1013904223u;
        return random;
    };
    const uint32_t coefficients[] = {0, 1, 0xFFFF, 0x8000, 0x7FFF, 0x1000, 0xF800, 0xDEAD8000};
    for (uint32_t trial = 0; trial < 768; ++trial) {
        DecoderCase f;
        f.count = 2 + trial % 7;
        f.coefficient1 = trial < 256 ? coefficients[trial % 8] : next();
        f.coefficient2 = trial < 256 ? coefficients[(trial / 8) % 8] : next();
        f.history(f.left_history, int32_t(next() & 0xFFFFu), int32_t(next() & 0xFFFFu));
        f.history(f.right_history, int32_t(next() & 0xFFFFu), int32_t(next() & 0xFFFFu));
        for (uint32_t pair = 0; pair < 4; ++pair) {
            f.block(pair, uint16_t(1 + (next() & 8191u)), uint16_t(1 + (next() & 8191u)), 0, 0);
            for (uint32_t i = 0; i < 16; ++i) {
                f.byte(f.encoded + pair * 36 + 2 + i, uint8_t(next() >> 24));
                f.byte(f.encoded + pair * 36 + 20 + i, uint8_t(next() >> 24));
            }
        }
        if (trial % 3 == 0) f.byte(f.encoded + (trial % (f.count / 2)) * 36 + (trial % 2) * 18, 0x80);
        INFO("trial ", trial);
        f.compare_original();
    }
    for (uint32_t byte = 0; byte < 256; ++byte) {
        DecoderCase f;
        f.block(0, 1, 8192, uint8_t(byte), uint8_t(255 - byte));
        f.compare_original();
    }
    for (const uint32_t count : {0u, 1u, 0xFFFFFFFFu, 0xFFFFFFFEu, 0x80000000u, 0x80000001u, 0x7FFFFFFFu}) {
        DecoderCase f;
        f.count = count;
        f.byte(f.encoded, 0x80);   // The largest positive count stops before writing output.
        f.compare_original();
    }
}

TEST_CASE("nibble decoder: private original comparison covers unaligned partial aliases and mutable lookup data") {
    for (uint32_t layout = 0; layout < 64; ++layout) {
        DecoderCase f;
        f.count = 6;
        f.coefficient1 = 0x12340F00;
        f.coefficient2 = 0xABCDFF80;
        const auto place = [&](uint32_t selector) {
            const xmem::GuestAddr starts[] = {f.encoded + 1, f.left_pcm + 1, f.right_pcm + 1, kNibbleTable + 1};
            return starts[selector % 4];
        };
        if (layout < 16) f.left_pcm = place(layout);
        else if (layout < 32) f.right_pcm = place(layout - 16);
        else if (layout < 48) f.left_history = place(layout - 32);
        else f.right_history = place(layout - 48);
        f.right_history = layout % 5 == 0 ? f.left_history + layout % 4 : f.right_history;
        for (uint32_t pair = 0; pair < 3; ++pair) f.block(pair, 257, 8192, 0x18, 0xF7);
        f.history(f.left_history, 12345, -32768);
        f.history(f.right_history, -23456, 32767);
        INFO("alias layout ", layout);
        f.compare_original();
    }
}
#endif
