// The progress object's spots (0x00039E10-0x0003A2B0): three 256-bit sets of spot numbers.
//   spots_open (+0xD8)           0x00039E10 sets a bit, 0x00039E40 tests one
//   spots_done (+0xF8)           0x00039E80 sets a bit in it and in spots_done_recently
//   spots_done_recently (+0x118) cleared by 0x00039F40, refilled from spots_done by 0x00039F60, counted by 0x00039FD0
// Every method that takes a spot number refuses 256 or more (CMP 0x100; JAE) before it touches a set. A reset opens
// and marks some spots from the tables 0x001EFD78 and 0x001EFDC8 (lifecycle.cpp). The dword table 0x001F8C38 gives
// each spot's stage number (0x0003A0A0, 0x0003A130), and 0x0003A2B0 numbers spots 28 to a stage.
#include "game/global.h"
#include "progress/detail.h"
#include "progress/progress.h"

namespace game::progress {
namespace {

constexpr uint32_t kSpots = 0x100;
constexpr uint32_t kSpotsPerStage = 0x1C;   // 0x0003A2B0: IMUL EAX,EAX,0x1C

uint32_t test_bit(const uint32_t* set, uint32_t spot) {
    return (set[spot >> 5] & detail::bit_mask(spot)) != 0 ? 1 : 0;
}

uint32_t spot_stage(uint32_t spot) {
    return global<uint32_t>(kSpotStages + spot * 4);
}

}  // namespace

void open_spot(Progress* self, uint32_t spot) {
    if (spot >= kSpots) return;
    self->spots_open[spot >> 5] |= detail::bit_mask(spot);
}

uint32_t spot_is_open(Progress* self, uint32_t spot) {
    if (spot >= kSpots) return 0;
    return test_bit(self->spots_open, spot);
}

void mark_spot_done(Progress* self, uint32_t spot) {
    if (spot >= kSpots) return;
    self->spots_done[spot >> 5] |= detail::bit_mask(spot);
    self->spots_done_recently[spot >> 5] |= detail::bit_mask(spot);
}

uint32_t spot_done_recently(Progress* self, uint32_t spot) {
    if (spot >= kSpots) return 0;
    return test_bit(self->spots_done_recently, spot);
}

// MOV ESI,[done]; AND ESI,mask; NOT ESI; AND ESI,[open]; TEST mask,ESI: open and not done.
uint32_t spot_open_not_done(Progress* self, uint32_t spot) {
    if (spot >= kSpots) return 0;
    const uint32_t mask = detail::bit_mask(spot);
    const uint32_t word = ~(self->spots_done[spot >> 5] & mask) & self->spots_open[spot >> 5];
    return (word & mask) != 0 ? 1 : 0;
}

// REP STOSD of 8 zero dwords.
void clear_recent_spots(Progress* self) {
    for (uint32_t& word : self->spots_done_recently) word = 0;
}

// Eight dword moves, in order.
void copy_done_to_recent_spots(Progress* self) {
    for (uint32_t i = 0; i < 8; ++i) self->spots_done_recently[i] = self->spots_done[i];
}

uint32_t count_recent_spots(Progress* self) {
    return detail::count_bits(self->spots_done_recently, 8);
}

// Every one of the 256 entries of 0x001F8C38 that equals the stage number (eight CMPs per pass, 32 passes). The
// original does not read ECX: it binds as stdcall.
uint32_t count_stage_spots(uint32_t stage_id) {
    const uint32_t number = stage_number(stage_id);
    uint32_t count = 0;
    for (uint32_t spot = 0; spot < kSpots; ++spot) {
        if (spot_stage(spot) == number) ++count;
    }
    return count;
}

// A spot counts when its bit is set in spots_done_recently and its entry of 0x001F8C38 is the stage number (the bit
// is tested first, the table read only for a set bit).
uint32_t count_recent_stage_spots(Progress* self, uint32_t stage_id) {
    const uint32_t number = stage_number(stage_id);
    uint32_t count = 0;
    for (uint32_t spot = 0; spot < kSpots; ++spot) {
        if (test_bit(self->spots_done_recently, spot) != 0 && spot_stage(spot) == number) ++count;
    }
    return count;
}

// IMUL EAX,EAX,0x1C; ADD EAX,spot: the spot number in 32 bits, then the usual check.
uint32_t spot_is_done(Progress* self, uint32_t stage, uint32_t spot) {
    const uint32_t number = stage * kSpotsPerStage + spot;
    if (number >= kSpots) return 0;
    return test_bit(self->spots_done, number);
}

}  // namespace game::progress
