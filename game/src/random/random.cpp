// The seeded random generator (random.h): 0x00066950.
#include "random/random.h"

#include "game/global.h"

namespace game::random {

// IMUL EAX,EAX,0x8D; ADD EAX,0x3CB; AND EAX,0x7FFF; MOV [ECX],EAX. Then FILD of the value and FMUL by the float at
// 0x001CB0EC, left in ST0 unrounded (spec M10-D6). Between them a JGE skips FADD 2^32 (0x001C4558), the fix-up the
// compiler emits for an unsigned value FILD read as negative; after the mask the value is below 2^15, so it never runs.
double next_fraction(Generator* self) {
    const uint32_t value = (self->state * 0x8D + 0x3CB) & 0x7FFF;   // the multiply and add wrap in 32 bits
    self->state = value;
    return double(int32_t(value)) * double(global<float>(kScale));
}

}  // namespace game::random
