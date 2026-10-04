// The silent play cursor (spec M3a §4.4) against a clock the test controls.
#include <doctest/doctest.h>
#include <xdsound/xdsound.h>

#include "../xkrnl/kernel_fixture.h"
#include "buffer.h"
#include "clock.h"

using namespace xdsound;

namespace {

uint64_t g_now = 0;
uint64_t fake_clock() { return g_now; }

// CRI's ring buffer (0x00141434): stereo 16-bit PCM at 44100 Hz, channels * 0x8000 bytes.
DSBUFFERDESC cri_desc(WAVEFORMATEX& wfx) {
    wfx = WAVEFORMATEX{1, 2, 44100, 44100 * 4, 4, 16, 0};
    return DSBUFFERDESC{0x18, 0x400A0, 2 * 0x8000, &wfx, nullptr, 0};
}

struct SoundFixture : KernelFixture {
    SoundFixture() {
        g_now = 1'000'000;
        detail::set_clock(&fake_clock);
        DirectSoundCreate(nullptr, &ds, nullptr);
    }
    ~SoundFixture() {
        IDirectSound_Release(ds);
        detail::set_clock(nullptr);   // back to KeQueryInterruptTime
    }
    void* ds = nullptr;
};

}  // namespace

TEST_CASE("a looping buffer's cursor advances at the byte rate and wraps") {
    SoundFixture f;
    WAVEFORMATEX wfx;
    DSBUFFERDESC desc = cri_desc(wfx);
    void* buf = nullptr;
    REQUIRE(IDirectSound_CreateSoundBuffer(f.ds, &desc, &buf, nullptr) == kDS_OK);
    REQUIRE(IDirectSoundBuffer_Play(buf, 0, 0, kPlayLooping) == kDS_OK);
    DWORD play = 0, write = 0;
    g_now += 10'000'000 / 100;   // 10 ms: 176,400 bytes/s * 0.01 s = 1764 bytes
    IDirectSoundBuffer_GetCurrentPosition(buf, &play, &write);
    CHECK(play == 1764);
    CHECK(write == play);
    g_now += 10'000'000;         // one more second: 176,400 bytes, wrapped in a 65,536-byte buffer
    IDirectSoundBuffer_GetCurrentPosition(buf, &play, nullptr);   // a NULL write cursor (0x0016C3C5)
    CHECK(play == (1764 + 176'400) % 65'536);
    CHECK(play % 4 == 0);        // always whole sample frames (nBlockAlign 4)
    DWORD status = 0;
    IDirectSoundBuffer_GetStatus(buf, &status);
    CHECK(status == (kStatusPlaying | kStatusLooping));
    IDirectSoundBuffer_Release(buf);
}

TEST_CASE("Stop clears the status at once and freezes the cursor (CRI polls GetStatus until 0, 0x00141689)") {
    SoundFixture f;
    WAVEFORMATEX wfx;
    DSBUFFERDESC desc = cri_desc(wfx);
    void* buf = nullptr;
    IDirectSound_CreateSoundBuffer(f.ds, &desc, &buf, nullptr);
    IDirectSoundBuffer_Play(buf, 0, 0, kPlayLooping);
    g_now += 100'000;
    IDirectSoundBuffer_Stop(buf);
    DWORD status = 1;
    IDirectSoundBuffer_GetStatus(buf, &status);
    CHECK(status == 0);
    DWORD a = 0, b = 0;
    IDirectSoundBuffer_GetCurrentPosition(buf, &a, nullptr);
    g_now += 10'000'000;
    IDirectSoundBuffer_GetCurrentPosition(buf, &b, nullptr);
    CHECK(a == b);
    IDirectSoundBuffer_Release(buf);
}

TEST_CASE("a one-shot buffer stops by itself at its end") {
    SoundFixture f;
    WAVEFORMATEX wfx{1, 1, 22050, 44100, 2, 16, 0};
    DSBUFFERDESC desc{0x18, 0, 0, &wfx, nullptr, 0};
    void* buf = nullptr;
    IDirectSound_CreateSoundBuffer(f.ds, &desc, &buf, nullptr);
    static uint8_t sound[4410];   // 0.1 s of game memory (SetBufferData, 0x0016C7BA)
    REQUIRE(IDirectSoundBuffer_SetBufferData(buf, sound, sizeof sound) == kDS_OK);
    IDirectSoundBuffer_Play(buf, 0, 0, 0);
    DWORD status = 0;
    g_now += 500'000;   // 50 ms: still playing
    IDirectSoundBuffer_GetStatus(buf, &status);
    CHECK(status == kStatusPlaying);
    g_now += 600'000;   // 110 ms in total: past the end
    IDirectSoundBuffer_GetStatus(buf, &status);
    CHECK(status == 0);
    DWORD play = 0;
    IDirectSoundBuffer_GetCurrentPosition(buf, &play, nullptr);
    CHECK(play == sizeof sound);   // the cursor stays at the end, never past it
    IDirectSoundBuffer_Release(buf);
}

TEST_CASE("SetLoopRegion and SetCurrentPosition shape where the cursor goes") {
    SoundFixture f;
    WAVEFORMATEX wfx;
    DSBUFFERDESC desc = cri_desc(wfx);
    void* buf = nullptr;
    IDirectSound_CreateSoundBuffer(f.ds, &desc, &buf, nullptr);
    IDirectSoundBuffer_SetLoopRegion(buf, 4096, 8192);   // (start, length), 0x0016CD9D
    IDirectSoundBuffer_SetCurrentPosition(buf, 4096);
    IDirectSoundBuffer_Play(buf, 0, 0, kPlayLooping);
    g_now += 10'000'000 / 10;   // 100 ms = 17,640 bytes from 4096
    DWORD play = 0;
    IDirectSoundBuffer_GetCurrentPosition(buf, &play, nullptr);
    CHECK(play == 4096 + (17'640 % 8192));
    IDirectSoundBuffer_Release(buf);
}

TEST_CASE("SetFrequency changes the rate without moving the cursor") {
    SoundFixture f;
    WAVEFORMATEX wfx;
    DSBUFFERDESC desc = cri_desc(wfx);
    void* buf = nullptr;
    IDirectSound_CreateSoundBuffer(f.ds, &desc, &buf, nullptr);
    IDirectSoundBuffer_Play(buf, 0, 0, kPlayLooping);
    g_now += 100'000;   // 10 ms at 44100 Hz: 1764 bytes
    IDirectSoundBuffer_SetFrequency(buf, 22050);
    DWORD play = 0;
    IDirectSoundBuffer_GetCurrentPosition(buf, &play, nullptr);
    CHECK(play == 1764);
    // 20 ms at 22050 Hz * 4 bytes = 88,200 bytes/s: 1764 more (10 ms would be 882, which is not a whole number of
    // 4-byte sample frames, and the cursor only ever sits on frame boundaries).
    g_now += 200'000;
    IDirectSoundBuffer_GetCurrentPosition(buf, &play, nullptr);
    CHECK(play == 1764 + 1764);
    IDirectSoundBuffer_Release(buf);
}

TEST_CASE("after SetFrequency the byte rate scales nAvgBytesPerSec, which is right for Xbox ADPCM too (spec M3a §4.4)") {
    SoundFixture f;
    // Xbox ADPCM (format tag 0x69): 36-byte blocks of 64 samples, so bytes per second is not rate * block size.
    // 44100 Hz * 36 / 64 = 24806 bytes/s (rounded down).
    WAVEFORMATEX wfx{0x69, 1, 44100, 24806, 36, 4, 0};
    DSBUFFERDESC desc{0x18, 0, 0x10000, &wfx, nullptr, 0};
    void* buf = nullptr;
    REQUIRE(IDirectSound_CreateSoundBuffer(f.ds, &desc, &buf, nullptr) == kDS_OK);
    REQUIRE(IDirectSoundBuffer_SetFrequency(buf, 22050) == kDS_OK);   // half the format's rate: half the byte rate
    REQUIRE(IDirectSoundBuffer_Play(buf, 0, 0, 0) == kDS_OK);
    g_now += 10'000'000;   // one second
    DWORD play = 0;
    IDirectSoundBuffer_GetCurrentPosition(buf, &play, nullptr);
    // 24806 * 22050 / 44100 = 12403 bytes, cut to whole 36-byte blocks. (The rate * block size formula gives 793,800.)
    CHECK(play == 12403 - 12403 % 36);
    IDirectSoundBuffer_Release(buf);
}
