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

#include "clock.h"
#include "sound_support.h"

using namespace xdsound;
using namespace sound_test;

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
    const xmem::GuestAddr ds = create_ds();
    constexpr DWORD kBytes = 2 * 0x8000;   // CRI's ring buffer (0x00141434)
    const xmem::GuestAddr buf = create_buffer(f, ds, WAVEFORMATEX{1, 2, 44100, 44100 * 4, 4, 16, 0}, 0x400A0, kBytes);

    std::atomic<bool> stop{false};
    std::atomic<int> bad_cursors{0};
    std::atomic<int> bad_statuses{0};
    std::atomic<int> reads{0};

    // The CRI side: polls the position and status over and over (0x001417B0, 0x00141689).
    // The reader's out-slots are guest memory made up front: g() copies into the fixture's scratch, which is neither
    // thread-safe nor large enough for a loop of this length.
    DWORD* const play_slot = f.block.make<DWORD>();
    DWORD* const write_slot = f.block.make<DWORD>();
    DWORD* const status_slot = f.block.make<DWORD>();
    const auto play_ptr = test_support::GuestBlock::ptr(play_slot);
    const auto write_ptr = test_support::GuestBlock::ptr(write_slot);
    const auto status_ptr = test_support::GuestBlock::ptr(status_slot);
    std::thread reader([&] {
        while (!stop.load()) {
            IDirectSoundBuffer_GetCurrentPosition(buf, play_ptr, write_ptr);
            IDirectSoundBuffer_GetStatus(buf, status_ptr);
            const DWORD play = *play_slot, write = *write_slot, status = *status_slot;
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
    const xmem::GuestAddr ds = create_ds();
    constexpr DWORD kEffects = 2048;
    // The blocks the two threads pass are guest memory made up front (g() is not thread-safe and the loops are long).
    uint8_t* const read_block = static_cast<uint8_t*>(f.block.bytes(8));
    uint8_t* const write_block = static_cast<uint8_t*>(f.block.bytes(8));
    const xmem::GuestAddr read_block_addr = test_support::GuestBlock::addr(read_block);
    const xmem::GuestAddr write_block_addr = test_support::GuestBlock::addr(write_block);
    std::atomic<bool> stop{false};
    std::atomic<int> torn{0};

    // The writer adds parameter blocks for new effect indexes and grows existing ones; the reader looks up the same map.
    std::thread reader([&] {
        while (!stop.load()) {
            for (DWORD index = 0; index < kEffects; ++index) {
                IDirectSound_GetEffectData(ds, index, 0x20, read_block_addr, 8);
                // Every write below stores the effect index in all 8 bytes, so a read is all zeros or all the index.
                for (int i = 0; i < 8; ++i)
                    if (read_block[i] != 0 && read_block[i] != uint8_t(index)) ++torn;
            }
        }
    });
    for (int round = 0; round < 40; ++round) {
        for (DWORD index = 0; index < kEffects; ++index) {
            for (int i = 0; i < 8; ++i) write_block[i] = uint8_t(index);
            IDirectSound_SetEffectData(ds, index, 0x20 + (round % 3) * 8, write_block_addr, 8, 0);
            IDirectSound_SetEffectData(ds, index, 0x20, write_block_addr, 8, 0);
        }
    }
    stop = true;
    reader.join();
    CHECK(torn.load() == 0);
    IDirectSound_Release(ds);
}
