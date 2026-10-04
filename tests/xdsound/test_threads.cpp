// xdsound is called from several guest threads at once (CRI's server and vsync threads poll buffers while game code
// starts and stops them), and the original serialises every DSOUND call with one critical section (plan Task 10 fix
// round 1; see libs/xdsound/src/lock.h). These tests hammer one object from two threads. A missing lock may still pass
// by luck on a given run; the lock in the code is the evidence.
#include <doctest/doctest.h>
#include <xdsound/xdsound.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <thread>

#include "../xkrnl/kernel_fixture.h"
#include "clock.h"

using namespace xdsound;

namespace {

std::atomic<uint64_t> g_threaded_now{1'000'000};
uint64_t threaded_clock() { return g_threaded_now.load(); }

}  // namespace

// A smoke test: it cannot detect a missing lock (a data race on these fields shows up as a torn value only by luck, and
// the cursor maths clamps most of them away). It checks that two threads can use one buffer without crashing and that
// every value the reader sees is sane. The second test below is the one that fails without the lock.
TEST_CASE("smoke: buffer calls from two threads never show an out-of-range cursor or status") {
    KernelFixture f;
    detail::set_clock(&threaded_clock);
    void* ds = nullptr;
    REQUIRE(DirectSoundCreate(nullptr, &ds, nullptr) == kDS_OK);
    WAVEFORMATEX wfx{1, 2, 44100, 44100 * 4, 4, 16, 0};
    constexpr DWORD kBytes = 2 * 0x8000;   // CRI's ring buffer (0x00141434)
    DSBUFFERDESC desc{0x18, 0x400A0, kBytes, &wfx, nullptr, 0};
    void* buf = nullptr;
    REQUIRE(IDirectSound_CreateSoundBuffer(ds, &desc, &buf, nullptr) == kDS_OK);

    std::atomic<bool> stop{false};
    std::atomic<int> bad_cursors{0};
    std::atomic<int> bad_statuses{0};
    std::atomic<int> reads{0};

    // The CRI side: polls the position and status over and over (0x001417B0, 0x00141689).
    std::thread reader([&] {
        while (!stop.load()) {
            DWORD play = 0, write = 0, status = 0xFFFFFFFF;
            IDirectSoundBuffer_GetCurrentPosition(buf, &play, &write);
            IDirectSoundBuffer_GetStatus(buf, &status);
            // A cursor is inside the buffer (a one-shot that ended parks it at the end), whole 4-byte frames only.
            if (play > kBytes || write > kBytes || play % 4 != 0) ++bad_cursors;
            if (status != 0 && status != kStatusPlaying && status != (kStatusPlaying | kStatusLooping)) ++bad_statuses;
            ++reads;
        }
    });

    // The reader is running before the game side starts, so the loop below overlaps with at least one read.
    for (int i = 0; i < 5000 && reads.load() == 0; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));

    // The game side: starts, stops, retunes and repositions the same buffer while the clock runs.
    for (int i = 0; i < 20000; ++i) {
        g_threaded_now += 5'000 + (i % 7) * 100'000;   // from 0.5 ms to 6 ms per step
        IDirectSoundBuffer_Play(buf, 0, 0, (i % 3) ? kPlayLooping : 0);
        IDirectSoundBuffer_SetFrequency(buf, (i % 2) ? 22050 : 44100);
        IDirectSoundBuffer_SetCurrentPosition(buf, (i % 5) * 4096);
        if (i % 4 == 3) IDirectSoundBuffer_Stop(buf);
    }
    stop = true;
    reader.join();

    CHECK(reads.load() > 0);   // true by construction: the loop above waited for the first read
    CHECK(bad_cursors.load() == 0);
    CHECK(bad_statuses.load() == 0);
    IDirectSoundBuffer_Release(buf);
    IDirectSound_Release(ds);
    detail::set_clock(nullptr);
}

TEST_CASE("effect parameters written on one thread are read safely on another") {
    KernelFixture f;
    void* ds = nullptr;
    REQUIRE(DirectSoundCreate(nullptr, &ds, nullptr) == kDS_OK);
    constexpr DWORD kEffects = 2048;
    std::atomic<bool> stop{false};
    std::atomic<int> torn{0};

    // The writer adds parameter blocks for new effect indexes and grows existing ones; the reader looks up the same map.
    std::thread reader([&] {
        while (!stop.load()) {
            for (DWORD index = 0; index < kEffects; ++index) {
                uint8_t block[8] = {};
                IDirectSound_GetEffectData(ds, index, 0x20, block, sizeof block);
                // Every write below stores the effect index in all 8 bytes, so a read is all zeros or all the index.
                for (uint8_t b : block)
                    if (b != 0 && b != uint8_t(index)) ++torn;
            }
        }
    });
    for (int round = 0; round < 40; ++round) {
        for (DWORD index = 0; index < kEffects; ++index) {
            uint8_t block[8];
            for (uint8_t& b : block) b = uint8_t(index);
            IDirectSound_SetEffectData(ds, index, 0x20 + (round % 3) * 8, block, sizeof block, 0);
            IDirectSound_SetEffectData(ds, index, 0x20, block, sizeof block, 0);
        }
    }
    stop = true;
    reader.join();
    CHECK(torn.load() == 0);
    IDirectSound_Release(ds);
}
