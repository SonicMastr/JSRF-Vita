// The look before a sleep in the kernel: both sides of the call ring look again for a short while when they have
// nothing to do, because the other side is usually only microseconds away (spec M30-D7).
#pragma once

#include <stdint.h>

namespace jet2::calls {

// Looks at `done` for about `spin_us` microseconds of `now_us`'s clock. True when `done` held in time.
// The first look comes before any clock read: the device thread asks before every record it plays, some 4000 times a
// frame, and a read of the Vita's clock costs 0.7 us (docs/superpowers/notes/2026-10-18-m18-game-thread-facts.md).
template <class Clock, class Done>
bool spin_for(Clock&& now_us, uint64_t spin_us, Done&& done) {
    if (done()) return true;
    const uint64_t until = now_us() + spin_us;
    for (;;) {
        // the clock is read only every 64 looks: a look is cheap, the Vita's clock is not
        for (int i = 0; i < 64; i++)
            if (done()) return true;
        if (now_us() >= until) return false;
    }
}

}  // namespace jet2::calls
