// A lock of one word for code that can use nothing else: Jet2's table of the game heap's blocks (host/crt.cpp), which
// every malloc and free of the program takes. It may not allocate, and a critical section's waiting list does
// (parking.cpp). The word is 0 when free and 1 when held.
//
// Jet2's own lock there only spins. On a PC the holder keeps running on another core and lets go at once. On the Vita
// a thread never loses its core to one of lower priority (SDK system guide, "The Kernel": the scheduler is "not
// time-sharing"), so a waiter that spins on the core of a holder of lower priority waits for ever. That was the run
// that stopped on 2026-12-23: the log writer (priority 185, cores 1 and 2) held the word inside free(), and the device
// thread (core 1) and the render thread (core 2), both higher, spun on it. A waiter here spins only briefly, then
// sleeps, which gives its core to the holder.
#pragma once

#include <stdint.h>

namespace jet2 {

// A holder that is running lets go within a few tries: it holds the word for about a dozen instructions.
constexpr unsigned kWordLockTries = 64;
// Long enough for a holder that had lost its core to be switched in and finish; short against a frame (16,667 us).
constexpr uint64_t kWordLockSleepUs = 100;

// Takes the lock, sleeping through `sleep` between rounds of tries. For the tests; the port calls jet2_word_lock.
void word_lock_with(volatile long* lock, void (*sleep)(uint64_t us));

}  // namespace jet2

extern "C" {
void jet2_word_lock(volatile long* lock);
void jet2_word_unlock(volatile long* lock);
}
