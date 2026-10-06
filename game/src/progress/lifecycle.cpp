// The progress object's reset (0x0003AED0), the spot maps' reset (0x0003B3C0), the resets that keep part of the old
// state (0x0003B420, 0x0003B5A0, 0x0003B640), the backup (0x0003B680, 0x0003B6A0, 0x0003B6F0, 0x0003B790) and the
// scalar deleting destructor (0x0003B7C0).
//
// The resets and restores first copy the save block to the scratch at 0x00231D40 (REP MOVSD of 0xD42 dwords), then
// take what they keep back from there: the scratch holds the object's bytes from +4, so object offset o is scratch
// byte o - 4.
#include "crt/malloc.h"
#include "game/global.h"
#include "progress/detail.h"
#include "progress/progress.h"

namespace game::progress {
namespace {

using detail::copy_dwords;

constexpr uint32_t kSpotsOpen = 0xD8;
constexpr uint32_t kSpotsDone = 0xF8;
constexpr uint32_t kSpotsDoneRecently = 0x118;
constexpr uint32_t kStartSpotCount = 20;          // 0x001EFD78: two passes of ten (ADD EAX,0x28; CMP EAX,0x50)
constexpr uint32_t kOpenSpotCount = 40;           // 0x001EFDC8: four passes of ten (CMP EAX,0xA0)
constexpr uint32_t kOptionDwords = 0x20;          // +0x2978-0x29F8, REP MOVSD with ECX = 0x20
constexpr uint32_t kFirstRecordTime = 0x30570;    // 198,000: 55:00 in 1/60 s
constexpr uint32_t kRecordTimeStep = 0xE10;       // 3,600: one minute

uint8_t* bytes(Progress* self) {
    return reinterpret_cast<uint8_t*>(self);
}
uint8_t* block(Progress* self) {
    return bytes(self) + kSaveBlock;
}
uint8_t* scratch() {
    return &global<uint8_t>(kSaveScratch);
}
// The scratch's copy of the object's dword at `offset`.
uint32_t scratch_dword(uint32_t offset) {
    return global<uint32_t>(kSaveScratch + offset - kSaveBlock);
}

void block_to_scratch(Progress* self) {
    copy_dwords(scratch(), block(self), kSaveBlockDwords);
}
// `count` dwords at object offset `offset` from the scratch.
void keep_from_scratch(Progress* self, uint32_t offset, uint32_t count) {
    copy_dwords(bytes(self) + offset, scratch() + (offset - kSaveBlock), count);
}

// One spot of a reset's tables in a set: OR of 1 << (spot & 31) into dword spot >> 5, unchecked.
void set_spot(Progress* self, uint32_t set, uint32_t spot) {
    detail::set_word(self, set, spot) |= detail::bit_mask(spot);
}

// What every "keeping" reset and restore takes back: the frame count (MOV EAX,[0x00231D4C]) and the options (REP MOVSD
// of 0x20 dwords from 0x002346B4).
void keep_frame_count(Progress* self) {
    self->frame_count = scratch_dword(0x10);
}
void keep_options(Progress* self) {
    keep_from_scratch(self, 0x2978, kOptionDwords);
}
// Flag set 3 (+0x98, 0x10 dwords: the loop from scratch offset 0x94 to 0xD4).
void keep_flag_set_3(Progress* self) {
    keep_from_scratch(self, 0x98, 16);
}
// The record tables (+0x2A9C, 0xA00 bytes: 16 * 4 copies of ten dwords from 0x002347D8).
void keep_records(Progress* self) {
    keep_from_scratch(self, 0x2A9C, uint32_t(sizeof self->records / 4));
}

}  // namespace

void reset(Progress* self) {
    // REP STOSD of 0xD42 zero dwords over the block, then the first fields again (MOV [EDX],EBP; MOV [ESI+0x10],EBP).
    for (uint32_t i = 0; i < kSaveBlockBytes; ++i) block(self)[i] = 0;
    self->counter = 0;
    self->frame_count = 0;
    self->status_bits = 0x46;
    // One loop of 0x10 clears the four flag sets (flag_set_0 is outside the block), one of 8 the three spot sets.
    for (uint32_t i = 0; i < 16; ++i) {
        self->flag_set_0[i] = 0;
        self->flag_sets[0][i] = 0;
        self->flag_sets[1][i] = 0;
        self->flag_sets[2][i] = 0;
    }
    for (uint32_t i = 0; i < 8; ++i) {
        self->spots_open[i] = 0;
        self->spots_done[i] = 0;
        self->spots_done_recently[i] = 0;
    }
    // The start spots are open and done (in all three sets), the open spots only open. The original's unrolled loops
    // load and store a spot's three dwords in varying orders, which would matter only for a spot of 256 or more (its
    // dword would be another set's): the tables hold spots 0-115 and 4-138.
    for (uint32_t i = 0; i < kStartSpotCount; ++i) {
        const uint32_t spot = global<uint32_t>(kStartSpots + i * 4);
        set_spot(self, kSpotsOpen, spot);
        set_spot(self, kSpotsDoneRecently, spot);
        set_spot(self, kSpotsDone, spot);
    }
    for (uint32_t i = 0; i < kOpenSpotCount; ++i) set_spot(self, kSpotsOpen, global<uint32_t>(kOpenSpots + i * 4));
    for (uint32_t& word : self->stage_bits) word = 0;
    for (auto& stage : self->stage_slots)
        for (auto& slot : stage) {
            slot[0] = 0xFFFFFFFFu;
            slot[1] = 0xFFFFFFFFu;
        }
    self->option_a = 0x3F59999A;   // 0.85f, stored through the stack as a dword
    self->option_b = 0x3F800000;   // 1.0f
    self->option_c = 1;
    self->value_29f8 = 0x1E;
    for (uint32_t& word : self->bits_2a1c) word = 0;
    // The record tables' placeholders: rank k of every stage and kind holds 198,000 + 3,600 * k (kind 1: 5 - k) and
    // the detail bytes k, 0, 0, then 0 (the loop runs EDX from 0x30570 to 0x34BC0 in steps of 0xE10).
    for (uint32_t stage = 0; stage < kStages; ++stage)
        for (uint32_t kind = 0; kind < kRecordKinds; ++kind)
            for (uint32_t k = 0; k < kRecordRanks; ++k) {
                RecordEntry& e = self->records[stage][kind][k];
                e.value = kind == 1 ? kRecordRanks - k : kFirstRecordTime + kRecordTimeStep * k;
                e.detail[0] = uint8_t(k);
                e.detail[1] = 0;
                e.detail[2] = 0;
                e.unused = 0;
            }
    insert_default_records();   // CALL 0x00077400: always into the object at 0x001EFFB0
    self->tally_1 = 0;
    self->tally_2 = 0;
}

// Both halves of spot_map from the 20 dwords at 0x001EFE68 (the source restarts for each half), and spot_map_values
// zeroed, a pair of stores per dword.
void reset_spot_maps(Progress* self) {
    for (uint32_t half = 0; half < 2; ++half)
        for (uint32_t row = 0; row < 4; ++row)
            for (uint32_t column = 0; column < 5; ++column) {
                self->spot_map[half][row][column] = global<uint32_t>(kSpotMapDefaults + (row * 5 + column) * 4);
                self->spot_map_values[half][row][column] = 0;
            }
}

// Keeps status bit 17 (AND 0x20000), flag set 3, the three spot sets, the frame count and the options.
void reset_keeping_flag_set_3(Progress* self) {
    block_to_scratch(self);
    reset(self);
    self->status_bits = scratch_dword(0x14) & 0x20000;
    keep_flag_set_3(self);
    // The three spot sets, a dword of each in turn (from 0x00231E14, 0x00231E34 and 0x00231E54).
    for (uint32_t i = 0; i < 8; ++i) {
        self->spots_open[i] = scratch_dword(kSpotsOpen + i * 4);
        self->spots_done[i] = scratch_dword(kSpotsDone + i * 4);
        self->spots_done_recently[i] = scratch_dword(kSpotsDoneRecently + i * 4);
    }
    keep_frame_count(self);
    keep_options(self);
}

void reset_keeping_records(Progress* self) {
    block_to_scratch(self);
    reset(self);
    keep_records(self);
    keep_frame_count(self);
    keep_options(self);
}

void reset_keeping_options(Progress* self) {
    block_to_scratch(self);
    reset(self);
    keep_options(self);
}

// REP MOVSD of 0xD42 dwords from +4 to +0x350C.
void back_up(Progress* self) {
    copy_dwords(self->backup, block(self), kSaveBlockDwords);
}

// The block goes to the scratch and the backup becomes the block; flag set 3 and the frame count come back.
void restore_keeping_flag_set_3(Progress* self) {
    block_to_scratch(self);
    copy_dwords(block(self), self->backup, kSaveBlockDwords);
    keep_flag_set_3(self);
    keep_frame_count(self);
}

void restore_keeping_records(Progress* self) {
    block_to_scratch(self);
    copy_dwords(block(self), self->backup, kSaveBlockDwords);
    keep_records(self);
    keep_frame_count(self);
}

void restore(Progress* self) {
    block_to_scratch(self);
    copy_dwords(block(self), self->backup, kSaveBlockDwords);
}

// The scalar deleting destructor, the vtable's one slot: the vtable is stored (the class has nothing else to destroy)
// and bit 0 of the flags frees the object through the game's free thunk 0x0004A900 (_free). Returns `self` (EAX).
Progress* destroy(Progress* self, uint32_t flags) {
    self->vtable = kVtable;
    if ((flags & 1) != 0) crt::free(xmem::guest(self));
    return self;
}

}  // namespace game::progress
