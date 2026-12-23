// The one-word lock of code that may not allocate: see word_lock.h.
#include "word_lock.h"

#include "os.h"

namespace jet2 {

void word_lock_with(volatile long* lock, void (*sleep)(uint64_t us)) {
    unsigned tries = 0;
    // __sync_lock_test_and_set writes 1 and returns what was there: 0 means this thread took the lock.
    while (__sync_lock_test_and_set(lock, 1) != 0) {
        if (++tries < kWordLockTries) continue;
        sleep(kWordLockSleepUs);
        tries = 0;
    }
}

}  // namespace jet2

void jet2_word_lock(volatile long* lock) { jet2::word_lock_with(lock, jet2::os::sleep_us); }

void jet2_word_unlock(volatile long* lock) { __sync_lock_release(lock); }
