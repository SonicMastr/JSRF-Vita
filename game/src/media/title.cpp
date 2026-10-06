// The media loader's title handlers (type 20): begin 0x00038EB0, is_loaded 0x00038ED0, get 0x00038EE0, and 0x00038F10,
// which the load step 0x00039410 calls on the title's .bin file (A:\Media\Title\Title?.bin, by language).
#include <cstddef>

#include "crt/malloc.h"
#include "game/global.h"
#include "media/media.h"

namespace game::media {

// 0x00038EB0: MOV [ECX+0x1774],0; MOV EAX,1; RET 4.
uint32_t title_begin(Loader* self, uint32_t /*unused*/) {
    self->title_state = 0;
    return 1;
}

// 0x00038ED0: MOV EAX,[ECX+0x1770]; RET 4.
uint32_t title_is_loaded(Loader* self, uint32_t /*unused*/) {
    return self->title_loaded;
}

// 0x00038EE0. The second argument selects (SUB EAX,0; JE / DEC EAX; JNE): 0 is title_objects, 1 is title_demo, and
// anything else 0; so is everything before the title is loaded.
xmem::GuestAddr title_get(Loader* self, uint32_t /*unused1*/, uint32_t which, uint32_t /*unused3*/) {
    if (self->title_loaded == 0) return 0;
    if (which == 0) return xmem::guest(&self->title_objects);
    if (which == 1) return xmem::guest(&self->title_demo);
    return 0;
}

namespace {

uint32_t& dword_at(xmem::GuestAddr address) {
    return global<uint32_t>(address);
}

// One section's items, gathered into a new array of their addresses (0x00038FF8 for section 0, 0x00038F5F for section
// 1). The count is stored first; an empty section stores a null array (EDX, still 0). Items are chained from the
// section's +0x10: {+0 data offset, +4 next item offset, +8 size}, both offsets relative to the section; an item of
// size 0 is absent and gives a null address. The array comes from malloc(count * 4), the product wrapping as
// LEA ECX,[EAX*4] does. At every step the original reads the item's +8, the array's address, the item's +0 (the store)
// and then its +4, and compares the index with the stored count afresh. Section 1's items are part tables, relocated
// as they are gathered (the call at 0x00038FB0, before the next item's offset is read).
void gather_items(xmem::GuestAddr section, xmem::GuestAddr* array, uint32_t* count, bool relocate) {
    *count = dword_at(section + 4);
    if (*count == 0) {
        *array = 0;
        return;
    }
    *array = crt::malloc(*count * 4);
    xmem::GuestAddr item = section + 0x10;
    for (uint32_t i = 0; i < *count; ++i) {
        if (dword_at(item + 8) != 0) {
            dword_at(*array + i * 4) = dword_at(item) + section;
            if (relocate) relocate_parts(&global<PartTableHeader>(dword_at(*array + i * 4)));
        } else {
            dword_at(*array + i * 4) = 0;
        }
        item = dword_at(item + 4) + section;
    }
}

}  // namespace

// 0x00038F10. The file: +0x04 the number of sections, and from +0x10 a chain of section entries {+0 section offset,
// +4 next entry offset}, both relative to the file. The loop reads each entry's section and the next entry before it
// looks at the section, and compares its index with the file's count afresh each time (CMP ECX,[EBX+4]). Only
// sections 0 and 1 are read.
void title_parse(Loader* self, xmem::GuestAddr file) {
    xmem::GuestAddr entry = file + 0x10;
    for (uint32_t index = 0; index < dword_at(file + 4); ++index) {
        const xmem::GuestAddr section = dword_at(entry) + file;
        entry = dword_at(entry + 4) + file;
        if (index == 0) gather_items(section, &self->title_section0, &self->title_section0_count, false);
        else if (index == 1) gather_items(section, &self->title_section1, &self->title_section1_count, true);
    }
}

}  // namespace game::media
