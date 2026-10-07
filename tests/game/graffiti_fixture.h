#pragma once
// Guest memory for the graffiti tests (game/src/graffiti/): the globals from 0x0022F000 (the task manager's pointer
// 0x0022FCE0, the registry 0x002314B0, the math result dword 0x00264BB4), then room for the test's spots, spot tasks
// and task manager from 0x00300000. empty_registry() and add_spot() build the registry by hand, as 0x0003E690 and
// 0x0003EE90 leave it, so the lookup and count tests do not depend on the code under test.
#include <cstdint>

#include "game/global.h"
#include "graffiti/graffiti.h"
#include "guest_memory.h"

namespace test_support {

class GraffitiFixture : public GuestMemory {
  public:
    static constexpr xmem::GuestAddr kManager = 0x00300000;    // a task::TaskManager, 0x8840 bytes
    static constexpr xmem::GuestAddr kSpots = 0x00310000;      // spot i at kSpots + i * kSpotStride
    static constexpr xmem::GuestAddr kSpotStride = 0x200;
    static constexpr xmem::GuestAddr kSpare = 0x00318000;      // the tests' other objects
    static constexpr xmem::GuestAddr kKernelLow = 0x0031F000;  // a fake kernel's (unused) memory, for unreachable
    static constexpr xmem::GuestAddr kKernelHigh = 0x00320000;

    GraffitiFixture() : GuestMemory(0x0022F000, kKernelHigh) {}

    game::graffiti::Registry& registry() { return game::global<game::graffiti::Registry>(game::graffiti::kRegistry); }
    static xmem::GuestAddr spot_address(uint32_t index) { return kSpots + index * kSpotStride; }
    game::graffiti::Spot& spot(uint32_t index) { return at<game::graffiti::Spot>(spot_address(index)); }

    // The registry as its constructor leaves it, with an empty query list.
    void empty_registry() {
        constexpr xmem::GuestAddr r = game::graffiti::kRegistry;
        at<uint32_t>(r) = game::graffiti::kRegistryVtable;
        at<uint32_t>(r + 4) = 1;
        for (uint32_t i = 0; i < 256; ++i) {
            at<uint32_t>(r + 8 + i * 4) = 0;
            at<uint32_t>(r + 0x408 + i * 4) = r + 8 + i * 4;
        }
        for (xmem::GuestAddr list : {r + 0x808, r + 0x810, r + 0x818}) {
            at<uint32_t>(list) = 0;
            at<uint32_t>(list + 4) = list;
        }
    }

    // Spot `index` with `key`, appended to its bucket and to both lists as 0x0003EE90 links it (each list's back link,
    // then its next field 0), with the fields the counts read set to a counted spot with no slots.
    game::graffiti::Spot& add_spot(uint32_t index, uint32_t key) {
        constexpr xmem::GuestAddr r = game::graffiti::kRegistry;
        const xmem::GuestAddr s = spot_address(index);
        at<uint32_t>(s + 0x9C) = key;
        append(r + 0x408 + (key & 0xFF) * 4, s, 0x100);   // the bucket: links at +0x100/+0x104
        append(r + 0x80C, s, 0x108);                       // the spot list: +0x108/+0x10C
        append(r + 0x814, s, 0x110);                       // the second list: +0x110/+0x114
        game::graffiti::Spot& made = spot(index);
        made.index_in_stage = 3;
        made.uncounted = 0;
        made.slot_count = 0;
        return made;
    }

  private:
    // TAILQ append: *last = element; element.prev = last; last = &element.next; element.next = 0.
    void append(xmem::GuestAddr last_link_field, xmem::GuestAddr element, uint32_t links) {
        const xmem::GuestAddr last = at<uint32_t>(last_link_field);
        at<uint32_t>(last) = element;
        at<uint32_t>(element + links) = last;
        at<uint32_t>(last_link_field) = element + links + 4;
        at<uint32_t>(element + links + 4) = 0;
    }
};

}  // namespace test_support
