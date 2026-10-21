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

namespace {

// The constants that tell the four mode-0 searches apart (0x000685E0, 0x000686D0, 0x000687D0, 0x000688B0). The search
// follows `primary` links from the cursor's record until a record with +8 set; if that is not the cursor it moves the
// cursor there. Otherwise it tries the other axis: from record `start` (`start_zero` when the record found is 0, else the
// first link followed, or the cursor record's +0x18) it takes the `start_link` link, and follows +0x14 links until a
// record with +8 set, giving up (cursor = the record found) at the link `stop_zero` names (the dword at
// groups[0] + stop_zero_offset) when that record is 0, else at the first link followed or the cursor record's +0x18.
struct Search {
    uint32_t primary;
    uint32_t start_link;
    uint32_t start_zero;
    bool start_from_first;
    bool stop_from_first;
    uint32_t stop_zero_offset;
};

uint32_t record_field(GuestAddr group, uint32_t record, uint32_t offset) {
    return *xmem::host<uint32_t>(group + (record << 5) + offset);
}

void search_groups(AnimHost* self, const Search& p) {
    const GuestAddr group = self->groups[0];
    uint32_t& cursor = header_dword(self, 8);
    const uint32_t current = cursor;
    const uint32_t first = record_field(group, current, p.primary);
    uint32_t found = first;
    while (record_field(group, found, 8) == 0) found = record_field(group, found, p.primary);
    if (found != current) {
        cursor = found;
        return;
    }
    const uint32_t start = found == 0 ? p.start_zero : p.start_from_first ? first : record_field(group, current, 0x18);
    uint32_t candidate = record_field(group, start, p.start_link);
    while (record_field(group, candidate, 8) == 0) {
        const uint32_t next = record_field(group, candidate, 0x14);
        const uint32_t stop = found == 0 ? *xmem::host<uint32_t>(group + p.stop_zero_offset)
                              : p.stop_from_first ? first : record_field(group, current, 0x18);
        if (next == stop) {
            cursor = found;
            return;
        }
        candidate = next;
    }
    if (candidate == 0xFFFFFFFFu) {
        cursor = found;
        return;
    }
    cursor = candidate;
}

}  // namespace

// 0x000685E0..0x000686CA.
void select_previous(AnimHost* self) {
    if (self->mode == 0) {
        search_groups(self, Search{0x18, 0x14, 2, true, true, 0x54});
    } else if (self->mode == 1) {
        // groups[1]: back from the cursor at [header + 0x18], wrapping to the last record, to a record with +8 set.
        const uint32_t count = header_dword(self, 0x14);
        int32_t index = int32_t(header_dword(self, 0x18)) - 1;
        if (index < 0) index = int32_t(count) - 1;
        while (record_field(self->groups[1], uint32_t(index), 8) == 0) {
            --index;
            if (index < 0) index = int32_t(count) - 1;
        }
        header_dword(self, 0x18) = uint32_t(index);
    }
}

// 0x000686D0..0x000687C6.
void select_next(AnimHost* self) {
    if (self->mode == 0) {
        search_groups(self, Search{0x1C, 0x14, 2, true, false, 0x54});
    } else if (self->mode == 1) {
        const int32_t count = int32_t(header_dword(self, 0x14));
        int32_t index = int32_t(header_dword(self, 0x18)) + 1;
        if (!(index < count)) index = 0;
        while (record_field(self->groups[1], uint32_t(index), 8) == 0) {
            ++index;
            if (!(index < count)) index = 0;
        }
        header_dword(self, 0x18) = uint32_t(index);
    }
}

// 0x000687D0..0x000688AB.
void step_back(AnimHost* self) {
    if (self->mode == 0) {
        search_groups(self, Search{0x10, 0x10, 2, false, true, 0x50});
    } else if (self->mode == 2) {
        // The column counter at [header + 0x28], wrapping to the count at [header + 0x24] minus one.
        uint32_t& column = header_dword(self, 0x28);
        --column;
        if (int32_t(column) < 0) column = header_dword(self, 0x24) - 1;
    }
}

// 0x000688B0..0x0006899A.
void step_forward(AnimHost* self) {
    if (self->mode == 0) {
        search_groups(self, Search{0x14, 0x14, 8, false, false, 0x114});
    } else if (self->mode == 2) {
        uint32_t& column = header_dword(self, 0x28);
        ++column;
        if (!(int32_t(column) <= int32_t(header_dword(self, 0x24) - 1))) column = 0;
    }
}

// 0x00067E70..0x00067E8B.
AnimHost* destroy_anim_host(AnimHost* self, uint32_t flags) {
    guest::thiscall(kAnimHostDestructor, xmem::guest(self));
    if (flags & 1) crt::free(xmem::guest(self));
    return self;
}

}  // namespace game::stage
