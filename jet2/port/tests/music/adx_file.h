// An ADX stream made for the test: 44.1 kHz stereo, looping, its loop start on a sector boundary as CRI's encoder
// puts it. The layout is what the decoder reads (CRI's adx_dcd.c): big-endian fields, 18-byte blocks of 32 samples a
// channel, the "(c)CRI" mark right before the data, and the footer 0x8001 padding the last sector.
#pragma once
#include <cstdint>
#include <cstring>
#include <vector>

#include "fake_console.h"

inline void put16(std::vector<uint8_t> &out, size_t at, uint32_t v) {
    out[at] = (uint8_t)(v >> 8);
    out[at + 1] = (uint8_t)v;
}

inline void put32(std::vector<uint8_t> &out, size_t at, uint32_t v) {
    put16(out, at, v >> 16);
    put16(out, at + 2, v & 0xffff);
}

// The loop runs from block loop_block to two samples short of block end_block (a block is 32 samples of each channel,
// 36 bytes): the game's songs end their loop in a block's middle.
inline std::vector<uint8_t> make_adx(uint32_t loop_block, uint32_t end_block) {
    const uint32_t end_sample = end_block * 32 - 2;
    const uint32_t before_loop = loop_block * 36;
    uint32_t header = 2048 - before_loop % 2048;
    while (header < 0x40) header += 2048;
    const uint32_t end_byte = header + end_block * 36;
    std::vector<uint8_t> out(end_byte, 0);

    put16(out, 0, 0x8000);
    put16(out, 2, header - 4);
    out[4] = 3;   // ADX
    out[5] = 18;  // bytes a block of one channel
    out[6] = 4;   // bits a sample
    out[7] = 2;   // channels
    put32(out, 8, 44100);
    put32(out, 12, end_sample + 1);
    put16(out, 0x10, 500);  // high pass
    out[0x12] = 3;          // version 3: the loop fields below
    put16(out, 0x16, 1);
    put32(out, 0x1c, loop_block * 32);
    put32(out, 0x20, header + before_loop);
    put32(out, 0x24, end_sample);
    put32(out, 0x28, end_byte);
    memcpy(&out[header - 6], "(c)CRI", 6);

    for (uint32_t block = 0; block < end_block * 2; block++) {
        const size_t at = header + block * 18;
        put16(out, at, 0x40);
        for (int i = 2; i < 18; i++) out[at + i] = (uint8_t)fake::random_below(256);
    }

    // the footer, to the end of the sector
    const size_t footer = out.size();
    out.resize((footer + 18 + 2047) / 2048 * 2048, 0);
    put16(out, footer, 0x8001);
    put16(out, footer + 2, (uint32_t)(out.size() - footer - 4));
    return out;
}

// A voice line: no loop, the header just long enough for the fields.
inline std::vector<uint8_t> make_voice(uint32_t blocks) {
    const uint32_t header = 0x24;
    std::vector<uint8_t> out(header + blocks * 36, 0);
    put16(out, 0, 0x8000);
    put16(out, 2, header - 4);
    out[4] = 3;
    out[5] = 18;
    out[6] = 4;
    out[7] = 2;
    put32(out, 8, 44100);
    put32(out, 12, blocks * 32);
    put16(out, 0x10, 500);
    out[0x12] = 3;
    memcpy(&out[header - 6], "(c)CRI", 6);
    for (uint32_t i = 0; i < blocks * 2; i++) {
        put16(out, header + i * 18, 0x40);
        for (int j = 2; j < 18; j++) out[header + i * 18 + j] = (uint8_t)fake::random_below(256);
    }
    const size_t footer = out.size();
    out.resize((footer + 18 + 2047) / 2048 * 2048, 0);
    put16(out, footer, 0x8001);
    put16(out, footer + 2, (uint32_t)(out.size() - footer - 4));
    return out;
}
