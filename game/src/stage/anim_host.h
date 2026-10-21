#pragma once
// The object with vtable 0x001CB0F8 (deleting destructor 0x00067E70) of the stage file: it holds a header record, three
// groups of 0x20-byte records, ten records of 0x50 bytes, and three save-file buffers with the entries that describe
// them. What it animates or hosts is not known yet [I]; fields no function here touches are padding.
#include <xmem/guest.h>

#include <cstddef>
#include <cstdint>

namespace game::stage {

using xmem::GuestAddr;

constexpr GuestAddr kAnimHostVtable = 0x001CB0F8;
constexpr GuestAddr kAnimIndexTable = 0x001FBA68;       // dwords: 0x00067850 and 0x00067A20 map an index through it
constexpr GuestAddr kAnimHostDestructor = 0x00067980;   // has a C++ exception frame (M12-D7): stays original

struct AnimHost {
    GuestAddr vtable;                  // +0x000: 0x001CB0F8
    uint8_t unknown_0x004[0xA0];
    uint32_t flags;                    // +0x0A4
    uint32_t mode;                     // +0x0A8: which table the cursor moves in (0: groups[0], 1: groups[1], 2: the column)
    uint8_t unknown_0x0AC[0x33C - 0xAC];
    GuestAddr header;                  // +0x33C: a record of dwords; +0x14 is how many records the groups hold
    GuestAddr groups[3];               // +0x340: arrays of 0x20-byte records; the fill function writes groups[1]
    uint8_t records[10][0x50];         // +0x34C
    uint8_t unknown_0x66C[0x678 - 0x66C];
    GuestAddr saves;                   // +0x678: 0x10-byte entries describing the save buffers
    GuestAddr save_buffers[3];         // +0x67C: the save-file buffers
    uint32_t marks[3][4];              // +0x688, +0x698, +0x6A8: a mark in the first dword of each row
};
static_assert(offsetof(AnimHost, flags) == 0xA4 && offsetof(AnimHost, header) == 0x33C &&
                  offsetof(AnimHost, groups) == 0x340 && offsetof(AnimHost, records) == 0x34C &&
                  offsetof(AnimHost, mode) == 0xA8 && offsetof(AnimHost, saves) == 0x678 && offsetof(AnimHost, save_buffers) == 0x67C &&
                  offsetof(AnimHost, marks) == 0x688,
              "the offsets the stage file's functions use");

// An entry of `saves` is 0x10 bytes: its dword +0x1C is the first marker (0x00067960 returns its address) and +0x24 the
// seconds; the entries for idx and idx + 2 are both used (0x000678D0).

// 0x000676A0 (thiscall, no argument): zeroes the header's first 0x30 bytes and sets its fields to the defaults
// (+0x04 9, +0x0C -1, +0x10 1, +0x14 3, +0x20 2, +0x24 2, +0x2C 1).
void reset_header(AnimHost* self);
// 0x00067730 (thiscall, RET 4): clears groups[1] (header+0x14 records of 0x20 bytes) and fills its records for `mode`:
// 1: index, 2, 1, 0; 0: index, 2, then 1 (when flags is 0 or the entry's marker is 1) and the entry's marker, from
// the entries of `saves`; anything else leaves it cleared.
void fill_group(AnimHost* self, uint32_t mode);
// 0x00067850 (thiscall that never reads ECX, RET 4; bound as stdcall): the dword of the index table at 0x001FBA68.
uint32_t index_table_value(uint32_t index);
// 0x00067860 (thiscall, RET 4): mode 0: the marks become the first entry's dwords +0x1C, +0x2C, +0x3C; mode 1: zeroed.
void set_marks(AnimHost* self, uint32_t mode);
// 0x00067A20 (thiscall, RET 4): the address of record number table[index] of the ten at +0x34C.
GuestAddr record_address(AnimHost* self, uint32_t index);
// 0x00067380 (thiscall, RET 4): the header's dword at index * 16 + 8.
uint32_t header_field(const AnimHost* self, uint32_t index);
// 0x000673A0 (thiscall, RET 8): the dword at +8 of record `record` (0x20 bytes each) of group `group`, or 0 when the
// group is not allocated.
uint32_t group_field(const AnimHost* self, uint32_t group, uint32_t record);
// 0x000678D0 (thiscall, RET 4): encodes the progress object into save buffer `index`, marks entry `index` (+0x1C = 1),
// and stores the progress object's counter and seconds in entry index + 2's first dword and entry index's +0x24.
// Returns 1. Lockstep-only: the save buffer is written through a pointer.
uint32_t write_save_slot(AnimHost* self, uint32_t index);
// 0x00067940 (thiscall, RET 4): whether the progress object accepts save buffer `index` (0 or 1).
uint32_t load_save_slot(AnimHost* self, uint32_t index);
// 0x00067960 (thiscall, no argument): the address of the first save entry's +0x1C, or 0 when there are no saves.
GuestAddr first_save_marker(const AnimHost* self);
// The cursor (a menu's selection, [header + 8] in mode 0, [header + 0x18] in mode 1, [header + 0x28] in mode 2): the four
// functions move it by one step. Each is a thiscall with no argument and returns nothing (EAX is not read).
// Mode 0 follows the links of groups[0]'s 0x20-byte records (+8 is non-zero for a record that can be selected; the links
// are at +0x10, +0x14, +0x18 and +0x1C) to the next selectable record, and when that leads back to the cursor tries the
// other axis; mode 1 steps through groups[1]'s records skipping the unselectable; mode 2 (0x000687D0, 0x000688B0 only)
// counts a column with wraparound.
// 0x000685E0: previous (links +0x18 then +0x14; modes 0 and 1).
void select_previous(AnimHost* self);
// 0x000686D0: next (links +0x1C then +0x14; modes 0 and 1).
void select_next(AnimHost* self);
// 0x000687D0: one back (links +0x10 then +0x14; modes 0 and 2).
void step_back(AnimHost* self);
// 0x000688B0: one forward (links +0x14 then +0x14; modes 0 and 2).
void step_forward(AnimHost* self);
// 0x00067E70 (thiscall, RET 4): the deleting destructor: runs 0x00067980 (kAnimHostDestructor, which has an exception
// frame and so stays original, called through game::guest) and, when bit 0 of `flags` is set, frees the object.
AnimHost* destroy_anim_host(AnimHost* self, uint32_t flags);

}  // namespace game::stage
