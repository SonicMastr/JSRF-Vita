#pragma once
// The game-progress object (spec M12 §3, survey `docs/superpowers/notes/2026-10-06-m12-frontier-survey.md` §4): the
// global at 0x001EFFB0 that holds what a save file holds. Its methods are 0x00039B50-0x0003B7E0 in the progress file S1;
// every caller passes ECX = 0x001EFFB0 (the call sites in symbols/calls.csv).
//
// The object, from its methods' reads and writes:
//   +0x0000          the vtable 0x001CA3D8 (one slot: the scalar deleting destructor 0x0003B7C0)
//   +0x0004-0x350C   the save block, 0xD42 dwords: what 0x0003AB60 encodes into a save file and 0x0003A920 decodes
//   +0x350C-0x6A14   a backup of the save block (0x0003B680 takes it, 0x0003B790 puts it back)
//   +0x6A14-0x7098   state outside the save: flag set 0, a tally, the "new record" marks and two small tables
// The object is at least 0x7098 bytes: 0x0003B3C0 writes up to there. Nothing shows its real size (it is a global, and
// its constructor proper only stores the vtable; 0x0003AED0 is the reset that the static initialiser and the "new game"
// methods call).
//
// Stage ids: several methods take a stage as an id (major << 16 | minor) and turn it into a stage number through the
// dword table 0x001EFC88, indexed (major % 10) * 10 + minor % 10 (stage_number below). The table has 60 entries
// (0x001EFD78 follows it); the stage numbers in it are 0-15.
//
// Conventions: every method is __thiscall (`this` in ECX, the callee pops its stack arguments); the portable functions
// take `self` first and game/hybrid binds them (spec M12-D4). Two of the methods do not read ECX (0x0003A0A0 binds as
// stdcall, 0x0003A910 as cdecl), and 0x00077400 is a cdecl function that fills the global object's records; their
// declarations say so.
#include <xmem/guest.h>

#include <cstddef>
#include <cstdint>

namespace game::progress {

// One entry of a record table (0x0003A690 reads it, 0x0003B7E0 inserts one): a value and three detail bytes.
struct RecordEntry {
    uint32_t value;      // a time in 1/60 s (kinds 0, 2, 3: lower is better) or a score (kind 1: higher is better)
    uint8_t detail[3];   // the low bytes of the submitted record's three detail dwords
    uint8_t unused;      // 0x0003AED0 zeroes it; nothing reads it
};
static_assert(sizeof(RecordEntry) == 8 && offsetof(RecordEntry, detail) == 4, "a dword and four bytes");

// What 0x0003B7E0 reads from its record argument: four dwords, of which the detail dwords' low bytes are kept.
struct RecordSubmission {
    uint32_t value;
    uint32_t detail[3];
};
static_assert(sizeof(RecordSubmission) == 16, "four dwords, read at +0, +4, +8 and +0xC");

// What 0x0003A690 fills: ten dwords, zeroed first, then the value and the three detail bytes zero-extended.
struct RecordView {
    uint32_t value;
    uint32_t detail[3];
    uint32_t unused[6];   // zeroed, never written otherwise
};
static_assert(sizeof(RecordView) == 0x28 && offsetof(RecordView, detail) == 4, "REP STOSD of 0xA dwords");

constexpr uint32_t kStages = 16;         // stage numbers 0-15 (the record table's and the stage bits' first index)
constexpr uint32_t kRecordKinds = 4;     // 0x0003B7E0's jump table 0x0003B928 has four cases
constexpr uint32_t kRecordRanks = 5;     // 0x0003B7E0 compares five entries
constexpr uint32_t kStageSlots = 0x50;   // 0x0003A340: CMP EDI,0x50; JAE

struct Progress {
    xmem::GuestAddr vtable;              // +0x0000: 0x001CA3D8 (0x0003B7C0 stores it)
    // --- The save block (+0x0004-0x350C) ---
    uint32_t counter;                    // +0x0004: 0x00039C70 increments it, 0x0003AE00 reports it
    uint32_t value_08;                   // +0x0008: 0x00039C80 sets it (nothing in this batch reads it)
    uint32_t value_0c;                   // +0x000C: 0x00039C90 sets it, 0x00039CA0 reads it
    uint32_t frame_count;                // +0x0010: 0x0003A900 adds one, 0x0003AE00 reports it / 60 (seconds)
    uint32_t status_bits;                // +0x0014: 32 bits (0x00039CF0, 0x00039D10); 0x0003AED0 sets it to 0x46
    uint32_t flag_sets[3][16];           // +0x0018, +0x0058, +0x0098: event flag sets 1-3, 512 bits each
    uint32_t spots_open[8];              // +0x00D8: 256 bits (0x00039E10, 0x00039E40, 0x00039EF0)
    uint32_t spots_done[8];              // +0x00F8: 256 bits (0x00039E80, 0x00039EF0, 0x0003A2B0)
    uint32_t spots_done_recently[8];     // +0x0118: 256 bits, set with spots_done, cleared and refilled separately
    uint32_t stage_bits[kStages];        // +0x0138: 32 bits per stage number (0x0003A2F0)
    uint32_t stage_slots[kStages][kStageSlots][2];   // +0x0178: two dwords per slot (0x0003A340-0x0003A400), all -1
    uint32_t option_a;                   // +0x2978: the bits of a float, 0.85f after a reset (0x0003A4A0, 0x0003A4C0)
    uint32_t option_b;                   // +0x297C: the bits of a float, 1.0f after a reset
    uint32_t option_c;                   // +0x2980: 1 after a reset (0x0003A4E0, 0x0003A4F0)
    uint8_t unknown_0x2984[0x74];        // +0x2984: the rest of the 32 option dwords a reset keeps (0x0003B420)
    uint32_t value_29f8;                 // +0x29F8: 0x1E after a reset (0x0003A500, 0x0003A510)
    uint32_t bits_29fc[8];               // +0x29FC: 256 bits (0x0003A520 sets one; nothing in this batch reads them)
    uint32_t bits_2a1c[32];              // +0x2A1C: 1,024 bits (0x0003A550, 0x0003A580, 0x0003A5C0)
    RecordEntry records[kStages][kRecordKinds][kRecordRanks];   // +0x2A9C: a 5-entry table per stage and kind
    uint32_t tally_1;                    // +0x349C: tally kind 1 (0x0003A750-0x0003A7B0, 0x0003AEA0)
    uint32_t tally_2;                    // +0x34A0: tally kind 2
    uint32_t saved_spot_map[5];          // +0x34A4: the first row of spot_map, as the save file keeps it
    uint32_t saved_spot_map_values[5];   // +0x34B8: the first row of spot_map_values
    uint32_t bits_34cc[16];              // +0x34CC: 512 bits (0x0003A890, 0x0003A8C0)
    // --- The backup (+0x350C-0x6A14) ---
    uint8_t backup[0x3508];              // +0x350C: a copy of the save block
    // --- Outside the save ---
    uint32_t flag_set_0[16];             // +0x6A14: event flag set 0, 512 bits
    uint32_t tally_0;                    // +0x6A54: tally kind 0
    uint32_t new_record[kStages][kRecordKinds][kRecordRanks];   // +0x6A58: 1 where 0x0003B7E0 last inserted a record
    uint32_t spot_map[2][4][5];          // +0x6F58: 0x0003B3C0 fills both halves from 0x001EFE68 (spot numbers)
    uint32_t spot_map_values[2][4][5];   // +0x6FF8: 0x0003B3C0 zeroes them
};
static_assert(offsetof(Progress, counter) == 0x0004 && offsetof(Progress, value_08) == 0x0008 &&
                  offsetof(Progress, value_0c) == 0x000C && offsetof(Progress, frame_count) == 0x0010 &&
                  offsetof(Progress, status_bits) == 0x0014 && offsetof(Progress, flag_sets) == 0x0018,
              "the save block's first fields");
static_assert(offsetof(Progress, spots_open) == 0x00D8 && offsetof(Progress, spots_done) == 0x00F8 &&
                  offsetof(Progress, spots_done_recently) == 0x0118 && offsetof(Progress, stage_bits) == 0x0138 &&
                  offsetof(Progress, stage_slots) == 0x0178,
              "the spot sets, the stage bits and the stage slots");
static_assert(offsetof(Progress, option_a) == 0x2978 && offsetof(Progress, option_b) == 0x297C &&
                  offsetof(Progress, option_c) == 0x2980 && offsetof(Progress, value_29f8) == 0x29F8 &&
                  offsetof(Progress, bits_29fc) == 0x29FC && offsetof(Progress, bits_2a1c) == 0x2A1C,
              "the options and the bit sets");
static_assert(offsetof(Progress, records) == 0x2A9C && offsetof(Progress, tally_1) == 0x349C &&
                  offsetof(Progress, tally_2) == 0x34A0 && offsetof(Progress, saved_spot_map) == 0x34A4 &&
                  offsetof(Progress, saved_spot_map_values) == 0x34B8 && offsetof(Progress, bits_34cc) == 0x34CC,
              "the records, the tallies and the saved spot-map rows");
static_assert(offsetof(Progress, backup) == 0x350C && offsetof(Progress, flag_set_0) == 0x6A14 &&
                  offsetof(Progress, tally_0) == 0x6A54 && offsetof(Progress, new_record) == 0x6A58 &&
                  offsetof(Progress, spot_map) == 0x6F58 && offsetof(Progress, spot_map_values) == 0x6FF8,
              "the backup and the state outside the save");
static_assert(sizeof(Progress) == 0x7098, "the last byte any method writes (0x0003B3C0) is +0x7097");

// The save block: 0xD42 dwords from +4 (REP MOVSD with ECX = 0xD42 in every copy of it).
constexpr uint32_t kSaveBlock = 0x0004;
constexpr uint32_t kSaveBlockDwords = 0xD42;
constexpr uint32_t kSaveBlockBytes = kSaveBlockDwords * 4;   // 0x3508

// A save file as 0x0003AB60 writes it and 0x0003A920 reads it: a 0x50-byte header, then the save block's bytes
// scrambled. The original scrambles 0x3510 bytes, 8 more than the block: they are the first bytes of the backup.
struct SaveHeader {
    uint32_t bit_counts[8];   // the number of set bits in the scrambled bytes at each position modulo 8
    int8_t rotations[32];     // a byte's rotation: |r| & 7 bits, right when r >= 0 (and left to undo it)
    uint8_t byte_order[8];    // where each of a group of 8 bytes goes: a permutation of 0-7
    uint8_t bit_order[8];     // where each bit of a byte goes: a permutation of 0-7
};
static_assert(sizeof(SaveHeader) == 0x50 && offsetof(SaveHeader, rotations) == 0x20 &&
                  offsetof(SaveHeader, byte_order) == 0x40 && offsetof(SaveHeader, bit_order) == 0x48,
              "20 dwords, copied with REP MOVSD");
constexpr uint32_t kScrambledBytes = 0x3510;                          // 0x0003AA8D: CMP EBX,0x3510
constexpr uint32_t kSaveFileBytes = sizeof(SaveHeader) + kScrambledBytes;   // 0x3560, what 0x0003A910 returns

// --- Globals ---
constexpr xmem::GuestAddr kProgress = 0x001EFFB0;          // the object
constexpr xmem::GuestAddr kVtable = 0x001CA3D8;            // its vtable
constexpr xmem::GuestAddr kStageNumbers = 0x001EFC88;      // 60 dwords: a stage id's stage number
constexpr xmem::GuestAddr kStartSpots = 0x001EFD78;        // 20 dwords: spots a reset opens and marks done
constexpr xmem::GuestAddr kOpenSpots = 0x001EFDC8;         // 40 dwords: spots a reset opens
constexpr xmem::GuestAddr kSpotMapDefaults = 0x001EFE68;   // 20 dwords: spot_map's rows after 0x0003B3C0
constexpr xmem::GuestAddr kSpotStages = 0x001F8C38;        // 256 dwords: each spot's stage number
constexpr xmem::GuestAddr kSaveScratch = 0x00231D40;       // 0x3510 bytes: a decoded save, or the block before a reset

// The stage number of a stage id: the dword at 0x001EFC88 + ((id >> 16) % 10 * 10 + (id & 0xFFFF) % 10) * 4, as
// 0x0003A0A0 and the others compute it (two unsigned DIVs by 10).
uint32_t stage_number(uint32_t stage_id);

// --- Event flags (flags.cpp) ---
// A flag id packs a kind (bits 0-2: 0-3 are valid), an index (bits 3-18: below 0x200) and a value (bit 19).
// Kind 0 is flag_set_0 (outside the save block), kinds 1-3 are flag_sets[kind - 1].
uint32_t flag_matches(Progress* self, uint32_t id);                         // 0x00039B50: 1 if the bit equals the value
void write_flag(Progress* self, uint32_t id);                               // 0x00039BE0: the bit becomes the value
uint32_t flags_all_match(Progress* self, const uint32_t* ids, uint32_t count);   // 0x00039D40: 1 if every id matches
void write_flags(Progress* self, const uint32_t* ids, uint32_t count);      // 0x00039D80
uint32_t flag_is_set(Progress* self, uint32_t kind, uint32_t index);        // 0x00039DB0
void set_flag(Progress* self, uint32_t kind, uint32_t index, uint32_t value);   // 0x00039DE0: value's bit 0
void clear_flag_set(Progress* self, uint32_t kind);                         // 0x0003AE20: kinds 0-3
void clear_status_bit(Progress* self, uint32_t bit);                        // 0x00039CF0: bits 0-31
uint32_t status_bit(Progress* self, uint32_t bit);                          // 0x00039D10: 1 if set (bits 0-31)
// 0x00039CB0 (status.cpp): sets status bit `bit` (0-31) and the task manager's game value 0x151 + bit to -1
// (task::set_value, 0x000127C0). Returns the original's EAX: set_value's, -1, or for a bit of 32 or more (nothing done)
// `self`'s address (MOV EAX,ECX on entry). Neither caller (0x0011AB5E, 0x0005B118) reads it.
uint32_t set_status_bit(Progress* self, uint32_t bit);
constexpr uint32_t kStatusValueBase = 0x151;   // ADD ECX,0x151: the game value of status bit 0

// --- Spots (spots.cpp) ---
void open_spot(Progress* self, uint32_t spot);                    // 0x00039E10: spots below 256
uint32_t spot_is_open(Progress* self, uint32_t spot);             // 0x00039E40
void mark_spot_done(Progress* self, uint32_t spot);               // 0x00039E80: in spots_done and spots_done_recently
uint32_t spot_done_recently(Progress* self, uint32_t spot);       // 0x00039EB0
uint32_t spot_open_not_done(Progress* self, uint32_t spot);       // 0x00039EF0
void clear_recent_spots(Progress* self);                          // 0x00039F40
void copy_done_to_recent_spots(Progress* self);                   // 0x00039F60
uint32_t count_recent_spots(Progress* self);                      // 0x00039FD0
uint32_t count_stage_spots(uint32_t stage_id);                    // 0x0003A0A0: stdcall, ECX is not read
uint32_t count_recent_stage_spots(Progress* self, uint32_t stage_id);   // 0x0003A130
uint32_t spot_is_done(Progress* self, uint32_t stage, uint32_t spot);   // 0x0003A2B0: spot stage * 28 + spot

// --- Values (values.cpp) ---
void increment_counter(Progress* self);                           // 0x00039C70
void set_value_08(Progress* self, uint32_t value);                // 0x00039C80
void set_value_0c(Progress* self, uint32_t value);                // 0x00039C90
void count_frame(Progress* self);                                 // 0x0003A900
void get_counter_and_seconds(Progress* self, uint32_t* out);      // 0x0003AE00: out[0], out[1]; null writes nothing
uint32_t save_file_size();                                        // 0x0003A910: cdecl, 0x3560
void set_stage_bit(Progress* self, uint32_t stage_id, uint32_t bit);   // 0x0003A2F0
uint32_t stage_slot(Progress* self, uint32_t stage_id, uint32_t slot, uint32_t half);   // 0x0003A340: -1 if invalid
void set_stage_slot(Progress* self, uint32_t stage_id, uint32_t slot, uint32_t half, uint32_t value);   // 0x0003A3A0
void fill_stage_slot(Progress* self, uint32_t stage_id, uint32_t slot, uint32_t half, uint32_t code);   // 0x0003A400
void set_options_ab(Progress* self, uint32_t a, uint32_t b);      // 0x0003A4A0: the bits of two floats
void get_options_ab(Progress* self, uint32_t* a, uint32_t* b);    // 0x0003A4C0
void set_option_c(Progress* self, uint32_t value);                // 0x0003A4E0
uint32_t option_c(Progress* self);                                // 0x0003A4F0
void set_value_29f8(Progress* self, uint32_t value);              // 0x0003A500
uint32_t value_29f8(Progress* self);                              // 0x0003A510
void set_bit_29fc(Progress* self, uint32_t bit);                  // 0x0003A520: bits below 256
void set_bit_2a1c(Progress* self, uint32_t bit);                  // 0x0003A550: bits below 1,024
uint32_t bit_2a1c(Progress* self, uint32_t bit);                  // 0x0003A580
uint32_t count_bits_2a1c(Progress* self);                         // 0x0003A5C0
void set_bit_34cc(Progress* self, uint32_t bit);                  // 0x0003A890: bits below 512
uint32_t bit_34cc(Progress* self, uint32_t bit);                  // 0x0003A8C0
void increment_tally(Progress* self, uint32_t kind);              // 0x0003A750: kinds 0-2
uint32_t tally(Progress* self, uint32_t kind);                    // 0x0003A780: 0 for another kind
void set_tally(Progress* self, uint32_t kind, uint32_t value);    // 0x0003A7B0
void clear_tally(Progress* self, uint32_t kind);                  // 0x0003AEA0
// spot_map[half][row][column] and spot_map_values[half][row][column], as the dword index 5 * (row + 4 * half) +
// column computed in 32 bits (none of the four checks its arguments).
void set_spot_map(Progress* self, uint32_t row, uint32_t column, uint32_t value, uint32_t half);         // 0x0003A7F0
uint32_t spot_map(Progress* self, uint32_t row, uint32_t column, uint32_t half);                        // 0x0003A820
void set_spot_map_value(Progress* self, uint32_t row, uint32_t column, uint32_t value, uint32_t half);  // 0x0003A840
uint32_t spot_map_value(Progress* self, uint32_t row, uint32_t column, uint32_t half);                  // 0x0003A870

// --- Records (records.cpp) ---
// Fills *out with the entry of rank `rank` and returns its new_record mark.
uint32_t get_record(Progress* self, uint32_t stage_id, uint32_t kind, uint32_t rank, RecordView* out);   // 0x0003A690
// Clears every new_record mark, then inserts the record where it ranks (if it does) and marks it.
void submit_record(Progress* self, uint32_t stage_id, uint32_t kind, const RecordSubmission* record);   // 0x0003B7E0
void insert_default_records();                                    // 0x00077400: cdecl, on the object at 0x001EFFB0

// --- Save files (save.cpp) ---
uint32_t load_save(Progress* self, const uint8_t* file);          // 0x0003A920: 0, or 1 if the bit counts differ
void write_save(Progress* self, uint8_t* file);                   // 0x0003AB60

// --- Resets, backups and the destructor (lifecycle.cpp) ---
void reset(Progress* self);                                       // 0x0003AED0
void reset_spot_maps(Progress* self);                             // 0x0003B3C0
void reset_keeping_flag_set_3(Progress* self);                    // 0x0003B420
void reset_keeping_records(Progress* self);                       // 0x0003B5A0
void reset_keeping_options(Progress* self);                       // 0x0003B640
void back_up(Progress* self);                                     // 0x0003B680
void restore_keeping_flag_set_3(Progress* self);                  // 0x0003B6A0
void restore_keeping_records(Progress* self);                     // 0x0003B6F0
void restore(Progress* self);                                     // 0x0003B790
Progress* destroy(Progress* self, uint32_t flags);                // 0x0003B7C0: frees the object if bit 0 is set

}  // namespace game::progress
