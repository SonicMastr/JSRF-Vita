// The progress object's single values, stage values, options, bit sets, tallies and spot maps (0x00039C70-0x00039C90,
// 0x0003A2F0-0x0003A8C0, 0x0003A900, 0x0003A910, 0x0003AE00, 0x0003AEA0). Most are one or two instructions.
#include "progress/detail.h"
#include "progress/progress.h"

namespace game::progress {
namespace {

using detail::at;

// The dword of stage_slots[stage][slot][half]: LEA EDX,[EAX+EAX*4]; SHL EDX,4 (number * 80); ADD EDX,slot;
// LEA EDX,[half+EDX*2+0x5E]; then [ECX+EDX*4] (0x5E * 4 = 0x178), all in 32 bits.
uint32_t& slot_dword(Progress* self, uint32_t stage_id, uint32_t slot, uint32_t half) {
    const uint32_t number = stage_number(stage_id);
    return at<uint32_t>(self, (half + (number * kStageSlots + slot) * 2 + 0x5E) * 4);
}

// The dword index 5 * (row + 4 * half) + column of a [2][4][5] table: LEA EAX,[row+half*4]; LEA EDX,[column+EAX*4];
// ADD EAX,EDX.
uint32_t& map_dword(Progress* self, uint32_t table, uint32_t row, uint32_t column, uint32_t half) {
    const uint32_t outer = row + half * 4;
    return at<uint32_t>(self, table + (outer + column + outer * 4) * 4);
}

constexpr uint32_t kSpotMap = 0x6F58;
constexpr uint32_t kSpotMapValues = 0x6FF8;

// The tally of kind 0-2 (0x0003A750's SUB 0; DEC; DEC chain), or null.
uint32_t* tally_of(Progress* self, uint32_t kind) {
    switch (kind) {
        case 0: return &self->tally_0;
        case 1: return &self->tally_1;
        case 2: return &self->tally_2;
        default: return nullptr;
    }
}

}  // namespace

void increment_counter(Progress* self) {
    ++self->counter;
}

void set_value_08(Progress* self, uint32_t value) {
    self->value_08 = value;
}

void set_value_0c(Progress* self, uint32_t value) {
    self->value_0c = value;
}

void count_frame(Progress* self) {
    ++self->frame_count;
}

// MOV EAX,0x88888889; MUL [ECX+0x10]; SHR EDX,5: the high half of the product shifted, which is frame_count / 60 for
// every dword (MSVC's exact reciprocal).
void get_counter_and_seconds(Progress* self, uint32_t* out) {
    if (out == nullptr) return;
    out[0] = self->counter;
    out[1] = uint32_t((uint64_t(self->frame_count) * 0x88888889u) >> 37);
}

// MOV EAX,0x3560; RET: the size of a save file. ECX is not read: it binds as cdecl.
uint32_t save_file_size() {
    return kSaveFileBytes;
}

// LEA EAX,[ECX+EDX*4+0x138], then OR [EAX],1 << (bit & 31). Neither the stage number nor the bit is checked.
void set_stage_bit(Progress* self, uint32_t stage_id, uint32_t bit) {
    at<uint32_t>(self, 0x138 + stage_number(stage_id) * 4) |= detail::bit_mask(bit);
}

// CMP EDI,-1; JE and CMP EDI,0x50; JAE: -1 for slot -1 or 80 and above. The half is not checked.
uint32_t stage_slot(Progress* self, uint32_t stage_id, uint32_t slot, uint32_t half) {
    if (slot == 0xFFFFFFFFu || slot >= kStageSlots) return 0xFFFFFFFFu;
    return slot_dword(self, stage_id, slot, half);
}

void set_stage_slot(Progress* self, uint32_t stage_id, uint32_t slot, uint32_t half, uint32_t value) {
    if (slot == 0xFFFFFFFFu || slot >= kStageSlots) return;
    slot_dword(self, stage_id, slot, half) = value;
}

// The code's low 3 bits, repeated ten times in bits 0-29 (LEA ESI,[EAX*8]; OR ESI,EAX, then nine of SHL ESI,3;
// OR ESI,EAX). Only slot -1 is refused; 80 and above reach the next stage's slots.
void fill_stage_slot(Progress* self, uint32_t stage_id, uint32_t slot, uint32_t half, uint32_t code) {
    if (slot == 0xFFFFFFFFu) return;
    const uint32_t bits = code & 7;
    uint32_t value = 0;
    for (uint32_t i = 0; i < 10; ++i) value = (value << 3) | bits;
    slot_dword(self, stage_id, slot, half) = value;
}

// The options are moved as dwords (MOV EAX,[ESP+4]), so a float's bits are kept as they are: they stay uint32_t here.
void set_options_ab(Progress* self, uint32_t a, uint32_t b) {
    self->option_a = a;
    self->option_b = b;
}

void get_options_ab(Progress* self, uint32_t* a, uint32_t* b) {
    *a = self->option_a;
    *b = self->option_b;
}

void set_option_c(Progress* self, uint32_t value) {
    self->option_c = value;
}

uint32_t option_c(Progress* self) {
    return self->option_c;
}

void set_value_29f8(Progress* self, uint32_t value) {
    self->value_29f8 = value;
}

uint32_t value_29f8(Progress* self) {
    return self->value_29f8;
}

// The three bit sets refuse a bit past their size (CMP 0x100, 0x400 or 0x200; JAE).
void set_bit_29fc(Progress* self, uint32_t bit) {
    if (bit >= 0x100) return;
    self->bits_29fc[bit >> 5] |= detail::bit_mask(bit);
}

void set_bit_2a1c(Progress* self, uint32_t bit) {
    if (bit >= 0x400) return;
    self->bits_2a1c[bit >> 5] |= detail::bit_mask(bit);
}

uint32_t bit_2a1c(Progress* self, uint32_t bit) {
    if (bit >= 0x400) return 0;
    return (self->bits_2a1c[bit >> 5] & detail::bit_mask(bit)) != 0 ? 1 : 0;
}

uint32_t count_bits_2a1c(Progress* self) {
    return detail::count_bits(self->bits_2a1c, 32);
}

void set_bit_34cc(Progress* self, uint32_t bit) {
    if (bit >= 0x200) return;
    self->bits_34cc[bit >> 5] |= detail::bit_mask(bit);
}

uint32_t bit_34cc(Progress* self, uint32_t bit) {
    if (bit >= 0x200) return 0;
    return (self->bits_34cc[bit >> 5] & detail::bit_mask(bit)) != 0 ? 1 : 0;
}

void increment_tally(Progress* self, uint32_t kind) {
    if (uint32_t* t = tally_of(self, kind)) ++*t;
}

// XOR EAX,EAX for a kind above 2.
uint32_t tally(Progress* self, uint32_t kind) {
    const uint32_t* t = tally_of(self, kind);
    return t != nullptr ? *t : 0;
}

void set_tally(Progress* self, uint32_t kind, uint32_t value) {
    if (uint32_t* t = tally_of(self, kind)) *t = value;
}

void clear_tally(Progress* self, uint32_t kind) {
    if (uint32_t* t = tally_of(self, kind)) *t = 0;
}

void set_spot_map(Progress* self, uint32_t row, uint32_t column, uint32_t value, uint32_t half) {
    map_dword(self, kSpotMap, row, column, half) = value;
}

uint32_t spot_map(Progress* self, uint32_t row, uint32_t column, uint32_t half) {
    return map_dword(self, kSpotMap, row, column, half);
}

void set_spot_map_value(Progress* self, uint32_t row, uint32_t column, uint32_t value, uint32_t half) {
    map_dword(self, kSpotMapValues, row, column, half) = value;
}

uint32_t spot_map_value(Progress* self, uint32_t row, uint32_t column, uint32_t half) {
    return map_dword(self, kSpotMapValues, row, column, half);
}

}  // namespace game::progress
