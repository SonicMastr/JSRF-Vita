// The voices behind the API, the mix clock's rendering and the outputs (spec M6-D1, D2, D6, D7, criterion 3).
#include <doctest/doctest.h>
#include <xdsound/xdsound.h>
#include <xplat/xplat.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "clock.h"
#include "mix_engine.h"
#include "mixer.h"
#include "sound_support.h"
#include "../support/allocation_count.h"
#include "../support/temp_path.h"

using namespace xdsound;
using namespace sound_test;

namespace {

uint64_t g_now = 0;
uint64_t fake_clock() { return g_now; }

// Keeps whatever the mix clock writes.
struct CaptureOutput : AudioOutput {
    std::vector<int16_t> samples;
    void write(const int16_t* frames, uint32_t count) override {
        samples.insert(samples.end(), frames, frames + 2 * count);
    }
};

// A DirectSound object on a fake clock, with a capture output set after DirectSoundCreate (so no kernel timer runs:
// the tests drive mix_until themselves).
struct MixFixture : KernelFixture {
    xmem::GuestAddr ds = 0;
    CaptureOutput capture;
    MixFixture() {
        g_now = 10'000'000;   // 1 s
        detail::set_clock(&fake_clock);
        detail::reset_mixing();
        ds = create_ds();
        set_outputs({&capture});
    }
    ~MixFixture() {
        set_outputs({});
        IDirectSound_Release(ds);
        detail::reset_mixing();
        detail::set_clock(nullptr);
    }
    // A buffer of 16-bit mono PCM at 48000 Hz whose every sample is `value`, looping.
    xmem::GuestAddr constant_buffer(int16_t value, DWORD flags = 0) {
        const xmem::GuestAddr b = create_buffer(*this, ds, WAVEFORMATEX{1, 1, 48000, 96000, 2, 16, 0}, flags, 48000 * 2);
        xmem::GuestAddr p1 = 0;
        DWORD n1 = 0;
        REQUIRE(IDirectSoundBuffer_Lock(b, 0, 0, g(&p1), g(&n1), 0, 0, kLockEntireBuffer) == kDS_OK);
        auto* samples = xmem::host<int16_t>(p1);
        for (DWORD i = 0; i < n1 / 2; ++i) samples[i] = value;
        return b;
    }
    // Renders 10 ms from now and returns the left and right of its first frame.
    std::pair<int, int> tick() {
        capture.samples.clear();
        detail::mix_until(g_now);
        g_now += 100'000;
        detail::mix_until(g_now);
        REQUIRE(capture.samples.size() == 480 * 2);   // 10 ms at 48 kHz
        return {capture.samples[0], capture.samples[1]};
    }
};

}  // namespace

TEST_CASE("a playing buffer is heard at its volume less its headroom; a stopped or released one is not") {
    MixFixture f;
    const xmem::GuestAddr b = f.constant_buffer(16384);   // 0.5
    CHECK(f.tick() == std::pair<int, int>{0, 0});            // not playing yet
    REQUIRE(IDirectSoundBuffer_Play(b, 0, 0, kPlayLooping) == kDS_OK);
    // A 2D buffer starts with 600 mB of headroom (FUN_001A062A): 0.5 * 10^(-0.3) * 32767 = 8211.
    std::pair<int, int> lr = f.tick();
    CHECK(lr.first == 8211);
    CHECK(lr.second == 8211);
    IDirectSoundBuffer_SetHeadroom(b, 0);                    // as CRI does for its music (0x00141459)
    CHECK(f.tick().first == 16383);                          // 0.5 * 32767
    IDirectSoundBuffer_SetVolume(b, -2000);                  // 0.1
    lr = f.tick();
    CHECK(lr.first == 1638);
    IDirectSoundBuffer_SetHeadroom(b, 600);                  // a further -6 dB: 0.1 * 0.501
    CHECK(f.tick().first == 821);
    IDirectSoundBuffer_Stop(b);
    CHECK(f.tick().first == 0);
    IDirectSoundBuffer_Play(b, 0, 0, kPlayLooping);
    CHECK(f.tick().first == 821);
    IDirectSoundBuffer_Release(b);
    CHECK(f.tick().first == 0);                              // released: out of the mixer before its memory went
}

TEST_CASE("3D settings: deferred ones wait for CommitDeferredSettings, and a buffer without CTRL3D ignores them") {
    MixFixture f;
    const xmem::GuestAddr b = f.constant_buffer(16384, 0x10);   // DSBCAPS_CTRL3D: no headroom
    const xmem::GuestAddr flat = f.constant_buffer(16384, 0x2000);   // DSBCAPS_MIXIN: no 3D, no headroom either
    IDirectSoundBuffer_Play(b, 0, 0, kPlayLooping);
    CHECK(f.tick() == std::pair<int, int>{16383, 16383});   // at the listener's position: ahead, full level
    IDirectSoundBuffer_SetPosition(b, 1, 0, 0, 1);         // hard right, deferred
    CHECK(f.tick() == std::pair<int, int>{16383, 16383});
    IDirectSound_CommitDeferredSettings(f.ds);
    CHECK(f.tick() == std::pair<int, int>{0, 16383});
    IDirectSound_SetPosition(f.ds, 2, 0, 0, 0);            // the listener moves past it, immediately: now it is left
    CHECK(f.tick() == std::pair<int, int>{16383, 0});
    IDirectSoundBuffer_Stop(b);
    IDirectSoundBuffer_SetPosition(flat, 1, 0, 0, 0);      // no CTRL3D: no 3D
    IDirectSoundBuffer_Play(flat, 0, 0, kPlayLooping);
    CHECK(f.tick() == std::pair<int, int>{16383, 16383});
    IDirectSoundBuffer_Release(b);
    IDirectSoundBuffer_Release(flat);
}

TEST_CASE("an immediate 3D call first commits the buffer's own deferred settings, as the original does") {
    MixFixture f;
    const xmem::GuestAddr b = f.constant_buffer(16384, 0x10);
    IDirectSoundBuffer_Play(b, 0, 0, kPlayLooping);
    IDirectSoundBuffer_SetPosition(b, 1, 0, 0, 1);        // deferred: hard right
    IDirectSoundBuffer_SetMinDistance(b, 2.0f, 0);        // immediate: commits the position, then the distance
    CHECK(f.tick() == std::pair<int, int>{0, 16383});     // right, at full level (d = 1 is inside 2)
    IDirectSound_CommitDeferredSettings(f.ds);            // nothing stale is left to overwrite it
    CHECK(f.tick() == std::pair<int, int>{0, 16383});
    IDirectSoundBuffer_Release(b);
}

TEST_CASE("a deferred commit publishes a coherent group of spatial voices to the mixer") {
    MixFixture f;
    // All voices pan together. A mixer tick may hear either commit, but never
    // some old left-panned voices together with some new right-panned voices.
    // Tiny looping buffers keep this a publication test rather than a memory test.
    std::vector<xmem::GuestAddr> buffers;
    for (int i = 0; i < 96; ++i) {
        const auto b = create_buffer(f, f.ds, WAVEFORMATEX{1, 1, 48000, 96000, 2, 16, 0}, 0x10, 4);
        auto* data = xmem::host<int16_t>(detail::as_buffer(b)->data);
        data[0] = data[1] = 32;
        REQUIRE(IDirectSoundBuffer_SetPosition(b, -1, 0, 0, 0) == kDS_OK);
        REQUIRE(IDirectSoundBuffer_Play(b, 0, 0, kPlayLooping) == kDS_OK);
        buffers.push_back(b);
    }
    struct CoherentOutput : AudioOutput {
        std::atomic<unsigned> mixed{0};
        std::atomic<unsigned> torn{0};
        std::atomic<unsigned> wrong_level{0};
        void write(const int16_t* samples, uint32_t count) override {
            for (uint32_t i = 0; i < count; ++i) {
                const int left = samples[2 * i], right = samples[2 * i + 1];
                if (left != 0 && right != 0) ++torn;
                // M6-D2 conversion: 96 * (32 / 32768) * 32767 truncates to3071.
                if (!((left == 3071 && right == 0) || (left == 0 && right == 3071))) ++wrong_level;
            }
            ++mixed;
        }
    } output;
    set_outputs({&output});
    const auto start = g_now;
    std::atomic<bool> stop{false};
    std::thread mixer([&] {
        uint64_t t = start;
        detail::mix_until(t);
        do {
            t += 1'000;
            detail::mix_until(t);
            std::this_thread::yield();
        } while (!stop.load());
    });
    while (output.mixed.load() == 0) std::this_thread::yield();
    unsigned failures = 0;
    for (int commit = 0; commit < 40; ++commit) {
        const float x = commit % 2 ? -1.0f : 1.0f;
        for (auto b : buffers) {
            if (IDirectSoundBuffer_SetPosition(b, x, 0, 0, 1) != kDS_OK) ++failures;
        }
        if (IDirectSound_CommitDeferredSettings(f.ds) != kDS_OK) ++failures;
    }
    stop = true;
    mixer.join();
    // Restore outputs before destroying the stack-owned publication observer.
    set_outputs({&f.capture});
    CHECK(failures == 0);
    CHECK(output.mixed.load() > 0);
    CHECK(output.torn.load() == 0);
    CHECK(output.wrong_level.load() == 0);
    for (auto b : buffers) IDirectSoundBuffer_Release(b);
}

TEST_CASE("a buffer playing the game's memory through SetBufferData is heard, and not after new data") {
    MixFixture f;
    // No memory of its own; MIXIN: no headroom.
    const xmem::GuestAddr b = create_buffer(f, f.ds, WAVEFORMATEX{1, 1, 48000, 96000, 2, 16, 0}, 0x2000, 0);
    // The game's sound-bank memory, 0.25 (the buffer plays it in place, so it stays in guest memory).
    constexpr size_t kSamples = 48000;
    auto* bank = static_cast<int16_t*>(f.block.bytes(kSamples * 2));
    std::fill(bank, bank + kSamples, int16_t(8192));
    REQUIRE(IDirectSoundBuffer_SetBufferData(b, test_support::GuestBlock::addr(bank), DWORD(kSamples * 2)) == kDS_OK);
    IDirectSoundBuffer_Play(b, 0, 0, kPlayLooping);
    CHECK(f.tick().first == 8191);   // 0.25 * 32767
    auto* other = static_cast<int16_t*>(f.block.bytes(kSamples * 2));
    std::fill(other, other + kSamples, int16_t(-8192));
    IDirectSoundBuffer_SetBufferData(b, test_support::GuestBlock::addr(other), DWORD(kSamples * 2));   // withdraw, then the new data
    IDirectSoundBuffer_Play(b, 0, 0, kPlayLooping);
    CHECK(f.tick().first == -8191);
    IDirectSoundBuffer_Release(b);
}

TEST_CASE("the device output starts its first write with a cushion and never holds more than 150 ms (spec M6-D7)") {
    std::string name, err;
    std::unique_ptr<AudioOutput> device = open_device_output(name, err, "dummy");
    REQUIRE_MESSAGE(device, err);
    CHECK_FALSE(name.empty());
    // Nothing is queued until the mix clock's first output, so the underrun count (spec M18-D5) starts with the sound.
    CHECK(device->queued_frames() == 0);
    const std::vector<int16_t> tick(480 * 2, 0);   // 10 ms
    device->write(tick.data(), 480);
    CHECK(device->queued_frames() > 480);   // the 50 ms cushion of silence came first
    for (int i = 0; i < 99; ++i) device->write(tick.data(), 480);   // 1 s offered at once
    // A write is dropped while more than 150 ms (7200 frames) is queued, so at most one tick lies beyond it.
    CHECK(device->queued_frames() <= 7200 + 480);
    CHECK(device->queued_frames() > 2400);
}

TEST_CASE("the mix clock renders exactly the frames between its ticks, whatever their lengths") {
    MixFixture f;
    const uint64_t start = g_now;
    detail::mix_until(start);                 // the first tick only sets the clock
    CHECK(f.capture.samples.empty());
    detail::mix_until(start + 123'457);       // 12.3457 ms
    detail::mix_until(start + 300'000);       // to 30 ms
    CHECK(f.capture.samples.size() == 1440 * 2);
    detail::mix_until(start + 300'000 + 50'000'000);   // a 5 s gap renders at most 1 s
    CHECK(f.capture.samples.size() == (1440 + 48000) * 2);
}

// The DPC runs at DISPATCH_LEVEL on the timer/DPC thread (spec M6-D2), where an allocation can fail or wait on the
// allocator's lock: a cold-cache GLES2 run on the Vita (2026-10-18) died in mix_until's operator new once a runtime
// shader compile had taken the whole newlib heap. Every tick renders into storage set aside when the outputs were set.
TEST_CASE("a mix tick allocates nothing, and writes each tick at once, frame for frame as the mixer renders it") {
    MixFixture f;
    // Keeps every write in storage reserved here, so the output allocates nothing either.
    struct ReservedOutput : AudioOutput {
        std::vector<int16_t> samples;
        std::vector<uint32_t> counts;
        ReservedOutput() {
            samples.reserve((480 + 33'600 + 48'000) * 2);
            counts.reserve(3);
        }
        void write(const int16_t* frames, uint32_t count) override {
            samples.insert(samples.end(), frames, frames + 2 * count);
            counts.push_back(count);
        }
    } output;
    set_outputs({&output});
    // A ramp rather than a constant, so a frame rendered at the wrong position would show.
    const xmem::GuestAddr b = create_buffer(f, f.ds, WAVEFORMATEX{1, 1, 48000, 96000, 2, 16, 0}, 0, 48000 * 2);
    auto* data = xmem::host<int16_t>(detail::as_buffer(b)->data);
    for (int i = 0; i < 48000; ++i) data[i] = int16_t((i * 37) % 30000 - 15000);
    IDirectSoundBuffer_SetHeadroom(b, 0);
    REQUIRE(IDirectSoundBuffer_Play(b, 0, 0, kPlayLooping) == kDS_OK);
    const uint64_t start = g_now;
    const uint64_t ends[3] = {start + 100'000,                    // 10 ms: 480 frames
                              start + 100'000 + 7'000'000,        // 0.7 s: 33,600 frames
                              start + 100'000 + 7'000'000 + 30'000'000};   // a 3 s gap: the last 1 s, 48,000 frames
    detail::mix_until(start);   // the first tick only sets the clock
    {
        test_support::ScopedAllocationCount count;
        for (const uint64_t end : ends) detail::mix_until(end);
        CHECK(count.allocations() == 0);
    }
    REQUIRE(output.counts == std::vector<uint32_t>{480, 33'600, 48'000});
    // The same frames rendered by a mixer of its own in one call each, converted as M6-D2's ticks convert.
    detail::Mixer reference;
    reference.set(&output, *detail::published_voice(*detail::as_buffer(b)));
    const uint64_t firsts[3] = {detail::output_frame_at(start), detail::output_frame_at(ends[0]),
                                detail::output_frame_at(ends[2]) - 48'000};
    size_t at = 0;
    unsigned wrong = 0;
    for (int tick = 0; tick < 3; ++tick) {
        std::vector<float> mixed(size_t(output.counts[size_t(tick)]) * 2, 0.0f);
        reference.render(firsts[tick], output.counts[size_t(tick)], mixed.data());
        for (const float x : mixed) {
            if (output.samples[at++] != int16_t(std::clamp(x, -1.0f, 1.0f) * 32767.0f)) ++wrong;
        }
    }
    CHECK(wrong == 0);
    set_outputs({&f.capture});
    IDirectSoundBuffer_Release(b);
}

TEST_CASE("the WAV output writes a 48 kHz stereo 16-bit file whose sizes are right after every flush") {
    const test_support::TempDir temp_dir("wav_output");
    const std::filesystem::path path = temp_dir.path() / "output.wav";
    std::string err;
    {
        std::unique_ptr<AudioOutput> wav = open_wav_output(path.string(), err);
        REQUIRE_MESSAGE(wav, err);
        const int16_t frames[6] = {1, -1, 2, -2, 3, -3};
        wav->write(frames, 3);
        wav->flush();
        wav->write(frames, 1);
    }   // the destructor flushes the last frame
    std::ifstream in(path, std::ios::binary);
    std::vector<char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    in.close();
    REQUIRE(bytes.size() == 44 + 4 * 4);
    uint32_t riff = 0, rate = 0, data = 0;
    uint16_t channels = 0, bits = 0;
    std::memcpy(&riff, &bytes[4], 4);
    std::memcpy(&channels, &bytes[22], 2);
    std::memcpy(&rate, &bytes[24], 4);
    std::memcpy(&bits, &bytes[34], 2);
    std::memcpy(&data, &bytes[40], 4);
    CHECK(std::string(&bytes[0], 4) == "RIFF");
    CHECK(std::string(&bytes[8], 8) == "WAVEfmt ");
    CHECK(riff == 36 + 16);
    CHECK(channels == 2);
    CHECK(rate == 48000);
    CHECK(bits == 16);
    CHECK(data == 16);
    int16_t last[2];
    std::memcpy(last, &bytes[44 + 12], 4);
    CHECK(last[0] == 1);
    CHECK(last[1] == -1);
}

// Spec M18-D5's late mix ticks: each DPC's lateness after the 10 ms boundary its timer was armed for, in kernel
// interrupt time (100 ns units); D5's threshold is 10 ms.
TEST_CASE("M18-D5: the mix clock records how late each tick ran and counts the ones later than 10 ms") {
    detail::tick_lateness().reset();
    detail::note_tick_ran(0, 5'000'000);              // not armed yet: nothing
    detail::note_tick_ran(100'000, 100'000);          // on time
    detail::note_tick_ran(200'000, 250'000);          // 5 ms late
    detail::note_tick_ran(300'000, 420'000);          // 12 ms late: one late tick
    detail::note_tick_ran(400'000, 390'000);          // a clock read before the boundary counts as on time
    const xkrnl::LatencySummary s = mix_tick_lateness();
    CHECK(s.count == 4);
    CHECK(s.over == 1);
    CHECK(s.max_ns == 12'000'000);
    detail::tick_lateness().reset();
}
