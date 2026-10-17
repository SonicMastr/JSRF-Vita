#include "media/nibble_decoder.h"

#include <xmem/guest.h>

#include <cstring>

namespace game::media {
namespace {

constexpr xmem::GuestAddr kNibbleTable = 0x001E0918;   // Signed low-nibble dwords, 0x001450E7 / 0x001450F9.

uint16_t load_word(const uint8_t* bytes) {
    uint16_t value;
    std::memcpy(&value, bytes, sizeof(value));
    return value;
}

void store_word(uint8_t* bytes, int32_t value) {
    const uint16_t bits = static_cast<uint16_t>(value);
    std::memcpy(bytes, &bits, sizeof(bits));
}

int32_t signed_word(uint32_t bits) {
    const uint32_t low = bits & 0xFFFFu;
    return low < 0x8000u ? int32_t(low) : int32_t(low) - 0x10000;
}

int32_t signed_dword(uint32_t bits) {
    // Keep the conversion defined even when bit 31 is set; the x86 ADD/IMUL results are bit patterns.
    return bits < 0x80000000u ? int32_t(bits) : int32_t(int64_t(bits) - 0x100000000LL);
}

int32_t shift_predictor(uint32_t bits) {
    // SAR 12 at 0x0014502B / 0x0014507B / 0x001450F3 / 0x0014514D: floor, including negative values.
    // Logical shift then explicit sign extension avoids C++17's implementation-defined signed right shift.
    const int32_t shifted = int32_t(bits >> 12);
    return (bits & 0x80000000u) != 0 ? shifted - 0x100000 : shifted;
}

struct History {
    int32_t newest;
    int32_t previous;
};

int32_t decode_sample(History& history, uint32_t nibble, uint32_t scale, uint32_t coefficient1,
                      uint32_t coefficient2) {
    // The original keeps only each IMUL/ADD's low dword, shifts the predictor sum, then adds the scaled nibble
    // (0x00145011-0x0014502E). Unsigned arithmetic implements both wrap points without signed overflow.
    const uint32_t prediction = coefficient1 * uint32_t(history.newest) + coefficient2 * uint32_t(history.previous);
    const uint32_t sample_bits = uint32_t(shift_predictor(prediction)) + nibble * scale;
    int32_t sample = signed_dword(sample_bits);
    if (sample > 32767) sample = 32767;
    if (sample < -32768) sample = -32768;   // 0x00145030-0x0014505B and the other three sample clamps.
    history.previous = history.newest;
    history.newest = sample;
    return sample;
}

uint32_t high_nibble(uint8_t packed) {
    // MOVSX byte; SAR 4 at 0x00145000-0x00145026 sign-extends the high four bits.
    const int32_t nibble = int32_t(packed >> 4);
    return uint32_t(nibble < 8 ? nibble : nibble - 16);
}

uint32_t low_nibble(uint8_t packed, const uint8_t* nibble_table) {
    uint32_t value;
    // Reload the guest table after high PCM stores, just as 0x001450E7 / 0x001450F9 do. It can alias output.
    std::memcpy(&value, nibble_table + uint32_t(packed & 15u) * 4, sizeof(value));
    return value;
}

uint32_t block_header(const uint8_t* bytes) {
    const uint16_t little_endian = load_word(bytes);
    // MOVZX BX,AH; MOV BH,AL at 0x00144FB0-0x00144FB9 swaps the encoded big-endian header.
    return ((uint32_t(little_endian) & 0xFFu) << 8) | (uint32_t(little_endian) >> 8);
}

}  // namespace

uint32_t decode_stereo_nibbles(const uint8_t* encoded, uint32_t block_count, uint8_t* left_pcm,
                               uint8_t* left_history, uint8_t* right_pcm, uint8_t* right_history,
                               uint32_t coefficient1, uint32_t coefficient2) {
    // Load all initial history words before any store, even for a nonpositive count (0x00144F6D-0x00144F8D).
    const int32_t right_newest = signed_word(load_word(right_history));
    History left{signed_word(load_word(left_history)), signed_word(load_word(left_history + 2))};
    History right{right_newest, signed_word(load_word(right_history + 2))};
    const uint32_t first_coefficient = uint32_t(signed_word(coefficient1));
    const uint32_t second_coefficient = uint32_t(signed_word(coefficient2));
    const uint8_t* nibble_table = xmem::host<uint8_t>(kNibbleTable);

    // CDQ; SUB; SAR 1 truncates signed block_count / 2 (0x00144F81-0x00144FA7). Only a positive result loops.
    const uint32_t pairs = (block_count & 0x80000000u) != 0 ? 0 : block_count / 2;
    for (uint32_t completed = 0; completed < pairs; ++completed) {
        const uint32_t left_header = block_header(encoded);
        if ((left_header & 0x8000u) != 0) return completed * 2;   // 0x00144FBD -> 0x00145201: no history flush.
        const uint32_t right_header = block_header(encoded + 18);
        if ((right_header & 0x8000u) != 0) return completed * 2;  // 0x00144FDB -> the same early exit.
        const uint32_t left_scale = (left_header & 0x1FFFu) + 1;   // 0x00144FC3-0x00144FC9.
        const uint32_t right_scale = (right_header & 0x1FFFu) + 1; // 0x00144FE6-0x00144FEC.

        for (uint32_t byte = 0; byte < 16; ++byte) {
            // The right byte and then the left byte are latched before any PCM store (0x00145000-0x00145004).
            // Future bytes and future headers remain live: output may overlap them.
            const uint8_t right_byte = encoded[20 + byte];
            const uint8_t left_byte = encoded[2 + byte];
            const int32_t left_high = decode_sample(left, high_nibble(left_byte), left_scale,
                                                    first_coefficient, second_coefficient);
            const int32_t right_high = decode_sample(right, high_nibble(right_byte), right_scale,
                                                     first_coefficient, second_coefficient);
            store_word(left_pcm, left_high);     // 0x001450B7: left high, then 0x001450C5: right high.
            store_word(right_pcm, right_high);

            const uint32_t left_low_nibble = low_nibble(left_byte, nibble_table);
            const uint32_t right_low_nibble = low_nibble(right_byte, nibble_table);
            const int32_t left_low = decode_sample(left, left_low_nibble, left_scale,
                                                   first_coefficient, second_coefficient);
            const int32_t right_low = decode_sample(right, right_low_nibble, right_scale,
                                                    first_coefficient, second_coefficient);
            store_word(left_pcm + 2, left_low);  // 0x00145187: left low, then 0x0014518E: right low.
            store_word(right_pcm + 2, right_low);
            left_pcm += 4;
            right_pcm += 4;
        }
        encoded += 36;   // Two 18-byte blocks: 0x00144FF5, 16 byte advances, then 0x001451C4 adds 18.
    }

    // 0x001451DC-0x001451F7: exact word-store order matters when histories overlap PCM or each other.
    store_word(left_history + 2, left.previous);
    store_word(left_history, left.newest);
    store_word(right_history + 2, right.previous);
    store_word(right_history, right.newest);
    return block_count;
}

}  // namespace game::media
