#pragma once
// Guest memory for the progress object's tests (spec M12 §3): the game's globals from 0x001EF000 to 0x00240000, which
// hold the object (0x001EFFB0), its tables (0x001EFC88-0x001EFEB8), the spots' stages (0x001F8C38), the default
// records' tables (0x0021C098-0x0021CA00), the RNG's state (0x0022E58C) and the save scratch (0x00231D40-0x00235250),
// with room for a test's own save file at kFile. Every table starts zeroed; a test writes the entries it needs, with
// values of its own (none of the game's data).
#include <cstdint>
#include <cstring>

#include "guest_memory.h"
#include "progress/progress.h"

namespace test_support {

class ProgressFixture : public GuestMemory {
  public:
    static constexpr xmem::GuestAddr kFile = 0x00236000;   // a save file: 0x3560 bytes
    static constexpr xmem::GuestAddr kSpare = 0x0023A000;  // room for a test's arrays

    ProgressFixture() : GuestMemory(0x001EF000, 0x00240000) {}

    game::progress::Progress& progress() { return at<game::progress::Progress>(game::progress::kProgress); }
    game::progress::Progress* self() { return &progress(); }

    // A stage id (major << 16 | minor) whose stage number the test sets: the table entry (major % 10) * 10 +
    // minor % 10 at 0x001EFC88.
    uint32_t stage_id(uint32_t major, uint32_t minor, uint32_t number) {
        at<uint32_t>(game::progress::kStageNumbers + ((major % 10) * 10 + minor % 10) * 4) = number;
        return major << 16 | minor;
    }
    // A dword of the object at byte offset `offset`.
    uint32_t& field(uint32_t offset) { return at<uint32_t>(game::progress::kProgress + offset); }
    uint8_t* scratch() { return &at<uint8_t>(game::progress::kSaveScratch); }
    uint8_t* file() { return &at<uint8_t>(kFile); }
};

}  // namespace test_support
