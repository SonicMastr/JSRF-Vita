#include "rng.h"

#include "game/global.h"
#include "split/split.h"

namespace game {
namespace {

constexpr uint32_t kState = 0x0022E58C;         // the generator's state
constexpr uint32_t kLastUnit = 0x00264BB4;      // rng_next_unit's last 16-bit value, kept by the original
constexpr uint32_t kUnitScale = 0x001E0E9C;     // the float rng_next_unit multiplies by
constexpr uint32_t kMultiplier = 0x55, kIncrement = 0x7F;

// The generator's sequence depends on the order of every call, which a split run does not keep: the worker refuses it
// (spec M25-D1, split.h).
uint32_t step(uint32_t multiplier) {
    split::refuse_on_worker("the random-number generator (0x0022E58C)");
    uint32_t& state = global<uint32_t>(kState);
    state = state * multiplier + kIncrement;   // wraps modulo 2^32, as the original's IMUL/ADD do
    return state;
}

}  // namespace

void rng_seed(uint32_t seed) {
    split::refuse_on_worker("rng_seed (0x0022E58C)");
    global<uint32_t>(kState) = seed;
}

uint32_t rng_next15() {
    return step(kMultiplier) & 0x7FFF;
}

float rng_next_unit() {
    const uint32_t low = step(kMultiplier) & 0xFFFF;
    global<uint32_t>(kLastUnit) = low;
    // The original loads the value with FILD and multiplies by the float in extended precision; the product of a
    // 16-bit integer and a float is exact in 40 bits, so rounding it to float once here gives the value its callers
    // store. Its only two callers (0x000156D1 and 0x000157E8 in FUN_00015520) multiply ST0 by 16384.0 (0x001C455C)
    // or 32768.0 (0x001C4554) and store a float with FSTP; scaling by a power of two commutes with rounding, so they
    // store the same value either way.
    return float(int32_t(low)) * global<float>(kUnitScale);
}

float planted_rng_next_unit() {
    const uint32_t low = step(kMultiplier + 1) & 0xFFFF;   // deliberately wrong (spec M7 §1 criterion 5)
    global<uint32_t>(kLastUnit) = low;
    return float(int32_t(low)) * global<float>(kUnitScale);
}

}  // namespace game
