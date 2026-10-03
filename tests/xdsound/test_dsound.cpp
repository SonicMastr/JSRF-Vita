// DirectSound objects, Lock, the effects image and effect data (spec M3a §4.4; notes §F).
#include <doctest/doctest.h>
#include <xdsound/xdsound.h>

#include <cstring>

#include "../xkrnl/kernel_fixture.h"

using namespace xdsound;

TEST_CASE("Lock returns real segments, splits at the end of the buffer, and tolerates NULL second segments") {
    KernelFixture f;
    void* ds = nullptr;
    REQUIRE(DirectSoundCreate(nullptr, &ds, nullptr) == kDS_OK);
    WAVEFORMATEX wfx{1, 2, 44100, 176400, 4, 16, 0};
    DSBUFFERDESC desc{0x18, 0x400A0, 0x10000, &wfx, nullptr, 0};
    void* buf = nullptr;
    REQUIRE(IDirectSound_CreateSoundBuffer(ds, &desc, &buf, nullptr) == kDS_OK);
    void *p1 = nullptr, *p2 = nullptr;
    DWORD n1 = 0, n2 = 0;
    // CRI's refill (0x00141A82): a range that wraps past the end.
    REQUIRE(IDirectSoundBuffer_Lock(buf, 0xF000, 0x2000, &p1, &n1, &p2, &n2, 0) == kDS_OK);
    CHECK(n1 == 0x1000);
    CHECK(n2 == 0x1000);
    REQUIRE(p1);
    REQUIRE(p2);
    CHECK(static_cast<uint8_t*>(p1) - static_cast<uint8_t*>(p2) == 0xF000);   // p2 is the buffer's start
    std::memset(p1, 1, n1);
    std::memset(p2, 2, n2);
    // The wrapper's whole-buffer lock (0x0016C8A9): offset and length ignored, NULL second segment.
    REQUIRE(IDirectSoundBuffer_Lock(buf, 0, 0, &p1, &n1, nullptr, nullptr, kLockEntireBuffer) == kDS_OK);
    CHECK(n1 == 0x10000);
    CHECK(static_cast<uint8_t*>(p1)[0] == 2);
    IDirectSoundBuffer_Release(buf);
    IDirectSound_Release(ds);
}

TEST_CASE("the effects image is accepted and effect parameters round-trip") {
    KernelFixture f;
    void* ds = nullptr;
    DirectSoundCreate(nullptr, &ds, nullptr);
    const uint8_t image[64] = {1, 2, 3};
    void* image_desc = nullptr;
    CHECK(IDirectSound_DownloadEffectsImage(ds, image, sizeof image, nullptr, &image_desc) == kDS_OK);
    // 0x0016DCA8: SetEffectData(ds, index, offset 0x20, &block, 8, DSFX_IMMEDIATE), then GetEffectData reads it back.
    const uint8_t block[8] = {9, 8, 7, 6, 5, 4, 3, 2};
    CHECK(IDirectSound_SetEffectData(ds, 3, 0x20, block, sizeof block, 0) == kDS_OK);
    uint8_t back[8] = {};
    CHECK(IDirectSound_GetEffectData(ds, 3, 0x20, back, sizeof back) == kDS_OK);
    CHECK(std::memcmp(back, block, 8) == 0);
    uint8_t untouched[4] = {0xFF, 0xFF, 0xFF, 0xFF};
    CHECK(IDirectSound_GetEffectData(ds, 7, 0x1C, untouched, 4) == kDS_OK);
    CHECK(untouched[0] == 0);   // never-set parameters read as zeros
    IDirectSound_Release(ds);
}

TEST_CASE("caps and speaker config answer what the originals do (plan Task 10 Step 1)") {
    KernelFixture f;
    void* ds = nullptr;
    DirectSoundCreate(nullptr, &ds, nullptr);
    DSCAPS caps{};
    CHECK(IDirectSound_GetCaps(ds, &caps) == kDS_OK);
    CHECK(caps.dwFree2DBuffers > 0);
    DWORD speakers = 0xFFFFFFFF;
    CHECK(IDirectSound_GetSpeakerConfig(ds, &speakers) == kDS_OK);
    CHECK(speakers == kDefaultSpeakerConfig);
    IDirectSound_Release(ds);
}

TEST_CASE("a pointer xdsound did not create is refused instead of dereferenced") {
    KernelFixture f;
    uint32_t junk[16] = {};
    DWORD status = 0;
    CHECK(IDirectSoundBuffer_GetStatus(junk, &status) == kDSErrInvalidCall);
}
