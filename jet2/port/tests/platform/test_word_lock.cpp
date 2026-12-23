// The one-word lock of code that may not allocate (platform/src/word_lock.h): a waiter gives its core away.
#include "word_lock.h"

#include <thread>
#include <vector>

#include "doctest.h"

namespace {

volatile long g_lock;
unsigned g_sleeps;
uint64_t g_slept_us;
unsigned g_free_after;  // the fake holder lets go during this sleep of the waiter

void counting_sleep(uint64_t us) {
    g_slept_us = us;
    if (++g_sleeps == g_free_after) g_lock = 0;
}

}  // namespace

TEST_CASE("a free word lock is taken without sleeping, and unlocking frees it") {
    g_lock = 0;
    g_sleeps = 0;
    jet2::word_lock_with(&g_lock, counting_sleep);
    CHECK(g_lock == 1);
    CHECK(g_sleeps == 0);
    jet2_word_unlock(&g_lock);
    CHECK(g_lock == 0);
}

TEST_CASE("a waiter of a held word lock sleeps until the holder lets go, then holds it") {
    // The hang this lock exists for (the device run of 2026-12-23 08:45): the holder was a thread of lower priority
    // that had lost its core, and waiters that only spun kept every core it could use. Here the holder "runs" only
    // while the waiter sleeps, and lets go in the waiter's third sleep.
    g_lock = 1;
    g_sleeps = 0;
    g_free_after = 3;
    jet2::word_lock_with(&g_lock, counting_sleep);
    CHECK(g_sleeps == 3);
    CHECK(g_slept_us == jet2::kWordLockSleepUs);
    CHECK(g_lock == 1);
    jet2_word_unlock(&g_lock);
}

TEST_CASE("the word lock excludes") {
    static volatile long lock = 0;
    static int counter = 0;
    std::vector<std::thread> pool;
    for (int thread = 0; thread < 4; ++thread) {
        pool.emplace_back([] {
            for (int i = 0; i < 20000; ++i) {
                jet2_word_lock(&lock);
                ++counter;
                jet2_word_unlock(&lock);
            }
        });
    }
    for (std::thread& thread : pool) thread.join();
    CHECK(counter == 80000);
    CHECK(lock == 0);
}
