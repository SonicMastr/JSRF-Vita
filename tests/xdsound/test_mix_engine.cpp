// The voices behind the API, the mix clock's rendering and the outputs (spec M6-D1, D2, D6, D7, criterion 3).
#include <doctest/doctest.h>
#include <xdsound/xdsound.h>
#include <xplat/xplat.h>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "../xkrnl/kernel_fixture.h"
#include "clock.h"
#include "mix_engine.h"
#include "mixer.h"

using namespace xdsound;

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
    void* ds = nullptr;
    CaptureOutput capture;
    MixFixture() {
        g_now = 10'000'000;   // 1 s
        detail::set_clock(&fake_clock);
        detail::reset_mixing();
        DirectSoundCreate(nullptr, &ds, nullptr);
        set_outputs({&capture});
    }
    ~MixFixture() {
        set_outputs({});
        IDirectSound_Release(ds);
        detail::reset_mixing();
        detail::set_clock(nullptr);
    }
    // A buffer of 16-bit mono PCM at 48000 Hz whose every sample is `value`, looping.
    void* constant_buffer(int16_t value, DWORD flags = 0) {
        WAVEFORMATEX wfx{1, 1, 48000, 96000, 2, 16, 0};
        DSBUFFERDESC desc{0x18, flags, 48000 * 2, &wfx, nullptr, 0};
        void* b = nullptr;
        REQUIRE(IDirectSound_CreateSoundBuffer(ds, &desc, &b, nullptr) == kDS_OK);
        void* p1 = nullptr;
        DWORD n1 = 0;
        REQUIRE(IDirectSoundBuffer_Lock(b, 0, 0, &p1, &n1, nullptr, nullptr, kLockEntireBuffer) == kDS_OK);
        auto* samples = static_cast<int16_t*>(p1);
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
    void* b = f.constant_buffer(16384);   // 0.5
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
    void* b = f.constant_buffer(16384, 0x10);   // DSBCAPS_CTRL3D: no headroom
    void* flat = f.constant_buffer(16384, 0x2000);   // DSBCAPS_MIXIN: no 3D, no headroom either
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
    void* b = f.constant_buffer(16384, 0x10);
    IDirectSoundBuffer_Play(b, 0, 0, kPlayLooping);
    IDirectSoundBuffer_SetPosition(b, 1, 0, 0, 1);        // deferred: hard right
    IDirectSoundBuffer_SetMinDistance(b, 2.0f, 0);        // immediate: commits the position, then the distance
    CHECK(f.tick() == std::pair<int, int>{0, 16383});     // right, at full level (d = 1 is inside 2)
    IDirectSound_CommitDeferredSettings(f.ds);            // nothing stale is left to overwrite it
    CHECK(f.tick() == std::pair<int, int>{0, 16383});
    IDirectSoundBuffer_Release(b);
}

TEST_CASE("a buffer playing the game's memory through SetBufferData is heard, and not after new data") {
    MixFixture f;
    WAVEFORMATEX wfx{1, 1, 48000, 96000, 2, 16, 0};
    DSBUFFERDESC desc{0x18, 0x2000, 0, &wfx, nullptr, 0};   // no memory of its own; MIXIN: no headroom
    void* b = nullptr;
    REQUIRE(IDirectSound_CreateSoundBuffer(f.ds, &desc, &b, nullptr) == kDS_OK);
    std::vector<int16_t> bank(48000, 8192);   // the game's sound-bank memory: 0.25
    REQUIRE(IDirectSoundBuffer_SetBufferData(b, bank.data(), DWORD(bank.size() * 2)) == kDS_OK);
    IDirectSoundBuffer_Play(b, 0, 0, kPlayLooping);
    CHECK(f.tick().first == 8191);   // 0.25 * 32767
    std::vector<int16_t> other(48000, -8192);
    IDirectSoundBuffer_SetBufferData(b, other.data(), DWORD(other.size() * 2));   // withdraw, then the new data
    IDirectSoundBuffer_Play(b, 0, 0, kPlayLooping);
    CHECK(f.tick().first == -8191);
    IDirectSoundBuffer_Release(b);
}

TEST_CASE("the device output starts with a cushion and never holds more than 150 ms (spec M6-D7)") {
    std::string name, err;
    std::unique_ptr<AudioOutput> device = open_device_output(name, err, "dummy");
    REQUIRE_MESSAGE(device, err);
    CHECK_FALSE(name.empty());
    CHECK(device->queued_frames() > 0);   // the 50 ms cushion of silence
    const std::vector<int16_t> tick(480 * 2, 0);   // 10 ms
    for (int i = 0; i < 100; ++i) device->write(tick.data(), 480);   // 1 s offered at once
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

TEST_CASE("the WAV output writes a 48 kHz stereo 16-bit file whose sizes are right after every flush") {
    const std::filesystem::path path = std::filesystem::temp_directory_path() / "jsrf_wav_output_test.wav";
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
    std::filesystem::remove(path);
}
