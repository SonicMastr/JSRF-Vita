// The progress object's save files (0x0003A920 reads one, 0x0003AB60 writes one; 0x0003A910 gives their size).
//
// A save file is a SaveHeader and 0x3510 scrambled bytes: the save block (+0x4-0x350C) and the backup's first 8 bytes.
// Byte i of the file comes from byte d = byte_order[i & 7] + (i & ~7) of the object's bytes from +4 (a permutation
// within each group of 8; d at or past 0x3510 reads as 0 and is not written back). Its bits are moved by bit_order
// (bit k of the source to bit bit_order[k]), then the byte is rotated by rotations[d & 31]: |r| & 7 bits, left for
// r >= 0. The header's bit_counts hold the set bits of the file bytes at each i & 7, which reading checks. Writing
// draws the rotations and both orders from the game's RNG (0x0014C2B0).
#include <cstring>

#include "game/global.h"
#include "progress/detail.h"
#include "progress/progress.h"
#include "rng.h"

namespace game::progress {
namespace {

uint32_t bits_in_byte(uint32_t b) {
    uint32_t n = 0;
    for (uint32_t k = 0; k < 8; ++k) n += (b >> k) & 1;
    return n;
}

// The rotation of a destination: MOVSX of the byte, NEG if negative, AND 7 (so -128 is 0); TEST CL,CL picks the way.
uint32_t rotation_bits(int8_t r) {
    const int32_t wide = r;
    return uint32_t(wide < 0 ? -wide : wide) & 7;
}

// Copies the two first rows of the spot maps between the object's state and the save block (0x0003A920 after reading,
// 0x0003AB60 before writing), interleaved as the originals move them.
void rows_to_spot_maps(Progress* self) {
    for (uint32_t c = 0; c < 5; ++c) {
        self->spot_map[0][0][c] = self->saved_spot_map[c];
        self->spot_map_values[0][0][c] = self->saved_spot_map_values[c];
    }
}
void spot_maps_to_rows(Progress* self) {
    for (uint32_t c = 0; c < 5; ++c) {
        self->saved_spot_map[c] = self->spot_map[0][0][c];
        self->saved_spot_map_values[c] = self->spot_map_values[0][0][c];
    }
}

// Shuffles 0-7: for each i, swap with (RNG >> 8) & 7 (MOV CL,[i]; MOV DL,[j]; MOV [i],DL; MOV [j],CL).
void shuffle(uint8_t* order) {
    for (uint32_t i = 0; i < 8; ++i) {
        const uint32_t j = (rng_next15() >> 8) & 7;
        const uint8_t a = order[i];
        order[i] = order[j];
        order[j] = a;
    }
}

}  // namespace

// The header is copied to the stack first (REP MOVSD of 0x14 dwords), then each file byte is read, counted, unscrambled
// and stored in the scratch at 0x00231D40. Only if every bit count matches does the scratch's first 0xD42 dwords
// become the save block, and the saved spot-map rows the live ones; the result is 0, or 1 for a mismatch.
uint32_t load_save(Progress* self, const uint8_t* file) {
    SaveHeader header;
    std::memcpy(&header, file, sizeof header);
    const uint8_t* bytes = file + sizeof(SaveHeader);
    uint8_t* scratch = &global<uint8_t>(kSaveScratch);
    uint32_t counts[8] = {};
    for (uint32_t i = 0; i < kScrambledBytes; ++i) {
        const uint32_t to = header.byte_order[i & 7] + (i >> 3) * 8;
        const uint32_t b = bytes[i];
        counts[i & 7] += bits_in_byte(b);
        // Undo the rotation: the other way round from writing.
        const int8_t r = header.rotations[to & 31];
        const uint32_t s = rotation_bits(r);
        const uint32_t rotated = r < 0 ? (b >> (8 - s)) | ((b << s) & 0xFF) : ((b << (8 - s)) & 0xFF) | (b >> s);
        // Bit k comes from bit bit_order[k] (SHR by CL, whose count x86 takes modulo 32; AND 1).
        uint32_t plain = 0;
        for (uint32_t k = 8; k-- > 0;) plain = (plain << 1) | ((rotated >> (header.bit_order[k] & 31)) & 1);
        if (to < kScrambledBytes) scratch[to] = uint8_t(plain);
    }
    for (uint32_t k = 0; k < 8; ++k) {
        if (counts[k] != header.bit_counts[k]) return 1;
    }
    detail::copy_dwords(reinterpret_cast<uint8_t*>(self) + kSaveBlock, scratch, kSaveBlockDwords);
    rows_to_spot_maps(self);
    return 0;
}

// The spot-map rows go into the block first. Then 32 RNG draws give the rotations (their low bytes) and two shuffles
// of 0-7 the orders, and each file byte is built from its source byte (or 0 past 0x3510), counted and stored; the
// header goes in front last.
void write_save(Progress* self, uint8_t* file) {
    spot_maps_to_rows(self);
    SaveHeader header{};
    for (int8_t& r : header.rotations) r = int8_t(uint8_t(rng_next15()));
    for (uint8_t i = 0; i < 8; ++i) header.byte_order[i] = header.bit_order[i] = i;
    shuffle(header.byte_order);
    shuffle(header.bit_order);
    const uint8_t* source = reinterpret_cast<const uint8_t*>(self) + kSaveBlock;
    uint8_t* bytes = file + sizeof(SaveHeader);
    for (uint32_t i = 0; i < kScrambledBytes; ++i) {
        const uint32_t from = header.byte_order[i & 7] + (i >> 3) * 8;
        const uint32_t b = from < kScrambledBytes ? source[from] : 0;
        // Bit k goes to bit bit_order[k] (SHL by CL, modulo 32): the result may pass bit 7, and only its low byte is
        // kept after the rotation, as the original keeps DL.
        uint32_t moved = 0;
        for (uint32_t k = 0; k < 8; ++k) moved |= ((b >> k) & 1) << (header.bit_order[k] & 31);
        const int8_t r = header.rotations[from & 31];
        const uint32_t s = rotation_bits(r);
        const uint32_t rotated = r < 0 ? ((moved << (8 - s)) & 0xFF) | (moved >> s)
                                       : (moved >> (8 - s)) | ((moved << s) & 0xFF);
        const uint8_t out = uint8_t(rotated);
        header.bit_counts[i & 7] += bits_in_byte(out);
        bytes[i] = out;
    }
    std::memcpy(file, &header, sizeof header);
}

}  // namespace game::progress
