// The animation host (anim_host.h).
#include "stage/anim_host.h"

#include <cstring>

#include "crt/malloc.h"
#include "game/global.h"
#include "game/guest.h"
#include "progress/progress.h"

namespace game::stage {
namespace {

// Record i of a group of 0x20-byte records, as eight dwords.
uint32_t* record_words(GuestAddr group, uint32_t i) {
    return xmem::host<uint32_t>(group + i * 0x20);
}

uint32_t& header_dword(const AnimHost* self, uint32_t offset) {
    return *xmem::host<uint32_t>(self->header + offset);
}

progress::Progress* progress_object() {
    return &global<progress::Progress>(progress::kProgress);
}

}  // namespace

// 0x000676A0..0x00067723.
void reset_header(AnimHost* self) {
    std::memset(xmem::host<uint8_t>(self->header), 0, 0x30);   // REP STOSD, 12 dwords
    header_dword(self, 0x00) = 0;
    header_dword(self, 0x04) = 9;
    header_dword(self, 0x0C) = 0xFFFFFFFFu;
    header_dword(self, 0x10) = 1;
    header_dword(self, 0x14) = 3;
    header_dword(self, 0x1C) = 0;
    header_dword(self, 0x20) = 2;
    header_dword(self, 0x24) = 2;
    header_dword(self, 0x2C) = 1;
}

// 0x00067730..0x00067843.
void fill_group(AnimHost* self, uint32_t mode) {
    if (self->groups[1] == 0) return;
    const uint32_t count = header_dword(self, 0x14);
    std::memset(xmem::host<uint8_t>(self->groups[1]), 0, size_t(count) << 5);   // SHL ECX,5; REP STOSD; REP STOSB
    if (mode == 1) {
        for (int32_t i = 0; i < int32_t(header_dword(self, 0x14)); ++i) {   // JLE / JL: signed
            uint32_t* record = record_words(self->groups[1], uint32_t(i));
            record[0] = uint32_t(i);
            record[1] = 2;
            record[2] = 1;
            record[3] = 0;
        }
    } else if (mode == 0) {
        if (self->saves == 0) return;
        GuestAddr entry = self->saves + 0x1C;
        for (int32_t i = 0; i < int32_t(header_dword(self, 0x14)); ++i, entry += 0x10) {
            uint32_t* record = record_words(self->groups[1], uint32_t(i));
            record[0] = uint32_t(i);
            record[1] = 2;
            const uint32_t marker = *xmem::host<uint32_t>(entry);
            if (self->flags == 0 || marker == 1) record[2] = 1;   // TEST EBX,EBX; JE; CMP [ESI],EDI(1); JNE
            record[3] = marker;
        }
    }
}

uint32_t index_table_value(uint32_t index) {
    return global<uint32_t>(kAnimIndexTable + index * 4);
}

// 0x00067860..0x000678AA. Mode 0 reads the first entry with no check that there is one.
void set_marks(AnimHost* self, uint32_t mode) {
    if (mode == 0) {
        const GuestAddr saves = self->saves;
        self->marks[0][0] = *xmem::host<uint32_t>(saves + 0x1C);
        self->marks[1][0] = *xmem::host<uint32_t>(saves + 0x2C);
        self->marks[2][0] = *xmem::host<uint32_t>(saves + 0x3C);
    } else if (mode == 1) {
        self->marks[0][0] = 0;
        self->marks[1][0] = 0;
        self->marks[2][0] = 0;
    }
}

// 0x00067A20..0x00067A3A.
GuestAddr record_address(AnimHost* self, uint32_t index) {
    return xmem::guest(self) + uint32_t(offsetof(AnimHost, records)) + index_table_value(index) * 0x50;   // LEA, SHL 4
}

// 0x00067380..0x00067391.
uint32_t header_field(const AnimHost* self, uint32_t index) {
    return *xmem::host<uint32_t>(self->header + (index << 4) + 8);
}

// 0x000673A0..0x000673BF.
uint32_t group_field(const AnimHost* self, uint32_t group, uint32_t record) {
    const GuestAddr base = *xmem::host<GuestAddr>(xmem::guest(self) + uint32_t(offsetof(AnimHost, groups)) + group * 4);
    if (base == 0) return 0;
    return *xmem::host<uint32_t>(base + (record << 5) + 8);
}

// 0x000678D0..0x0006792F.
uint32_t write_save_slot(AnimHost* self, uint32_t index) {
    const GuestAddr saves = self->saves;
    const GuestAddr buffer =
        *xmem::host<GuestAddr>(xmem::guest(self) + uint32_t(offsetof(AnimHost, save_buffers)) + index * 4);
    progress::write_save(progress_object(), xmem::host<uint8_t>(buffer));
    const GuestAddr entry = saves + (index << 4);
    *xmem::host<uint32_t>(entry + 0x1C) = 1;
    uint32_t counter_and_seconds[2];
    progress::get_counter_and_seconds(progress_object(), counter_and_seconds);
    *xmem::host<uint32_t>(saves + ((index + 2) << 4)) = counter_and_seconds[0];
    *xmem::host<uint32_t>(entry + 0x24) = counter_and_seconds[1];
    return 1;
}

// 0x00067940..0x0006795F.
uint32_t load_save_slot(AnimHost* self, uint32_t index) {
    const GuestAddr buffer =
        *xmem::host<GuestAddr>(xmem::guest(self) + uint32_t(offsetof(AnimHost, save_buffers)) + index * 4);
    return progress::load_save(progress_object(), xmem::host<const uint8_t>(buffer)) != 0 ? 1 : 0;   // NEG; SBB; NEG
}

// 0x00067960..0x00067970.
GuestAddr first_save_marker(const AnimHost* self) {
    return self->saves != 0 ? self->saves + 0x1C : 0;
}

// 0x00067E70..0x00067E8B.
AnimHost* destroy_anim_host(AnimHost* self, uint32_t flags) {
    guest::thiscall(kAnimHostDestructor, xmem::guest(self));
    if (flags & 1) crt::free(xmem::guest(self));
    return self;
}

}  // namespace game::stage
