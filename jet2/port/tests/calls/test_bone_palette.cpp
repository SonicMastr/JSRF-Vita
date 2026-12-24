// jet2_SetBonePalette (calls/entry_points.h): the constants of a whole skeleton in one call leave the registers, and the
// bytes in them, that the game's loop leaves: D3DDevice_SetVertexShaderConstant(first + 4 * bone, the bone's matrix
// transposed, 4) for each bone in turn.
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <string>
#include <vector>

#include "device_side.h"
#include "doctest.h"
#include "entry_points.h"
#include "game_side.h"
#include "test_engine.h"
#include "waiting_names.h"

using fake::bytes_text;
using test::Engine;

namespace {

// A scalar argument as the fake device layer writes one.
std::string scalar(uint64_t value) {
    char text[24];
    snprintf(text, sizeof text, " 0x%" PRIx64, value);
    return text;
}

// Bones of 16 floats whose every bit pattern differs, with a -0, a signalling NaN and an infinity among them.
std::vector<float> bones(uint32_t count) {
    std::vector<uint32_t> bits(count * 16);
    for (size_t i = 0; i < bits.size(); i++) bits[i] = 0x3F800000u + static_cast<uint32_t>(i) * 0x1021u;
    if (count > 0) {
        bits[1] = 0x80000000u;
        bits[6] = 0x7FA00001u;
        bits[11] = 0xFF800000u;
    }
    std::vector<float> matrices(bits.size());
    if (!bits.empty()) memcpy(matrices.data(), bits.data(), bits.size() * 4);
    return matrices;
}

// The registers the loop writes, as one run from `first`: each bone's call, cut where Jet2 cuts a call.
std::vector<uint32_t> loop_registers(int32_t first, const std::vector<float>& matrices, uint32_t count) {
    std::vector<uint32_t> written;
    for (uint32_t bone = 0; bone < count; bone++) {
        const int32_t at = first + static_cast<int32_t>(bone) * 4;
        if (at >= 96) break;
        const uint32_t registers = 96 - at < 4 ? static_cast<uint32_t>(96 - at) : 4u;
        for (uint32_t row = 0; row < registers; row++) {
            for (uint32_t column = 0; column < 4; column++) {
                uint32_t bits;
                memcpy(&bits, &matrices[bone * 16 + column * 4 + row], 4);   // transposed
                written.push_back(bits);
            }
        }
    }
    return written;
}

void play_one_palette(jet2::calls::Mode mode, int32_t first, uint32_t count) {
    CAPTURE(first);
    CAPTURE(count);
    Engine engine(mode);
    const std::vector<float> matrices = bones(count);
    const std::vector<uint32_t> expected = loop_registers(first, matrices, count);
    jet2_SetBonePalette(first, matrices.data(), count);
    D3DDevice_DrawVertices(4, 0, 3);   // the record is played before the draw
    jet2_calls_enter_waiting(JET2_WAITING_D3DDevice_Swap);
    const std::vector<std::string> texts = fake::device_texts();
    if (expected.empty()) {
        REQUIRE(texts.size() == 1);
        CHECK(texts[0].find("D3DDevice_DrawVertices") == 0);
        return;
    }
    REQUIRE(texts.size() == 2);
    CHECK(texts[0] == "D3DDevice_SetVertexShaderConstant" + scalar(static_cast<uint32_t>(first)) +
                          scalar(expected.size() / 4) + bytes_text(expected.data(), expected.size() * 4));
}

}  // namespace

TEST_CASE("bone palette: one call with the registers and bytes of the loop, inline and in thread mode") {
    for (jet2::calls::Mode mode : {jet2::calls::Mode::Inline, jet2::calls::Mode::Thread}) {
        for (uint32_t count : {0u, 1u, 2u, 5u, 21u, 22u, 30u}) play_one_palette(mode, 11, count);
        play_one_palette(mode, -96, 48);   // all 192 registers
        play_one_palette(mode, 93, 2);
        play_one_palette(mode, 96, 2);     // nothing is set from register 96 on, as Jet2 does
    }
}

TEST_CASE("bone palette: in thread mode the matrices are read before the call returns") {
    Engine engine(jet2::calls::Mode::Thread);
    std::vector<float> matrices = bones(21);
    const std::vector<uint32_t> expected = loop_registers(11, matrices, 21);
    fake::hold_draws(true);
    D3DDevice_DrawVertices(4, 0, 3);
    jet2_SetBonePalette(11, matrices.data(), 21);
    memset(matrices.data(), 0, matrices.size() * 4);   // the game moves the skeleton on
    fake::hold_draws(false);
    jet2_calls_enter_waiting(JET2_WAITING_D3DDevice_Swap);
    REQUIRE(fake::device_calls().size() == 2);
    CHECK(fake::device_calls()[1].text == "D3DDevice_SetVertexShaderConstant" + scalar(11) +
                                              scalar(expected.size() / 4) +
                                              bytes_text(expected.data(), expected.size() * 4));
    CHECK_FALSE(fake::device_calls()[1].on_game_thread);
}
