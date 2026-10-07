// DirectSound objects, Lock, the effects image and effect data (spec M3a §4.4; notes §F).
#include <doctest/doctest.h>
#include <xdsound/xdsound.h>

#include <cstring>

#include "buffer.h"
#include "kernel_state.h"
#include "sound_support.h"

using namespace xdsound;
using namespace sound_test;

TEST_CASE("Lock returns real segments, splits at the end of the buffer, and tolerates NULL second segments") {
    KernelFixture f;
    const xmem::GuestAddr ds = create_ds();
    const xmem::GuestAddr buf = create_buffer(f, ds, WAVEFORMATEX{1, 2, 44100, 176400, 4, 16, 0}, 0x400A0, 0x10000);
    xmem::GuestAddr a1 = 0, a2 = 0;
    DWORD n1 = 0, n2 = 0;
    // CRI's refill (0x00141A82): a range that wraps past the end.
    REQUIRE(IDirectSoundBuffer_Lock(buf, 0xF000, 0x2000, g(&a1), g(&n1), g(&a2), g(&n2), 0) == kDS_OK);
    CHECK(n1 == 0x1000);
    CHECK(n2 == 0x1000);
    REQUIRE(a1);
    REQUIRE(a2);
    CHECK(a1 - a2 == 0xF000);   // a2 is the buffer's start
    CHECK(a1 < 0x0A000000);     // contiguous memory is inside the guest arena's 4 GB: a guest address, not a host pointer
    std::memset(xmem::host<uint8_t>(a1), 1, n1);
    std::memset(xmem::host<uint8_t>(a2), 2, n2);
    // The wrapper's whole-buffer lock (0x0016C8A9): offset and length ignored, NULL second segment.
    REQUIRE(IDirectSoundBuffer_Lock(buf, 0, 0, g(&a1), g(&n1), 0, 0, kLockEntireBuffer) == kDS_OK);
    CHECK(n1 == 0x10000);
    CHECK(xmem::host<uint8_t>(a1)[0] == 2);
    IDirectSoundBuffer_Release(buf);
    IDirectSound_Release(ds);
}

TEST_CASE("the effects image is accepted and effect parameters round-trip") {
    KernelFixture f;
    const xmem::GuestAddr ds = create_ds();
    uint8_t* image = static_cast<uint8_t*>(f.block.bytes(64));
    image[0] = 1;
    image[1] = 2;
    image[2] = 3;
    xmem::GuestAddr image_desc = 0;
    CHECK(IDirectSound_DownloadEffectsImage(ds, test_support::GuestBlock::addr(image), 64, 0, g(&image_desc)) == kDS_OK);
    CHECK(image_desc != 0);   // the descriptor is a pool block the game could hold
    // 0x0016DCA8: SetEffectData(ds, index, offset 0x20, &block, 8, DSFX_IMMEDIATE), then GetEffectData reads it back.
    uint8_t block[8] = {9, 8, 7, 6, 5, 4, 3, 2};
    CHECK(IDirectSound_SetEffectData(ds, 3, 0x20, g(block, 8), 8, 0) == kDS_OK);
    uint8_t back[8] = {};
    CHECK(IDirectSound_GetEffectData(ds, 3, 0x20, g(back, 8), sizeof back) == kDS_OK);
    CHECK(std::memcmp(back, block, 8) == 0);
    uint8_t untouched[4] = {0xFF, 0xFF, 0xFF, 0xFF};
    CHECK(IDirectSound_GetEffectData(ds, 7, 0x1C, g(untouched, 4), 4) == kDS_OK);
    CHECK(untouched[0] == 0);   // never-set parameters read as zeros
    IDirectSound_Release(ds);
}

TEST_CASE("caps and speaker config answer what the originals do (plan Task 10 Step 1)") {
    KernelFixture f;
    const xmem::GuestAddr ds = create_ds();
    DSCAPS caps{};
    CHECK(IDirectSound_GetCaps(ds, g(&caps)) == kDS_OK);
    CHECK(caps.dwFree2DBuffers > 0);
    DWORD speakers = 0xFFFFFFFF;
    CHECK(IDirectSound_GetSpeakerConfig(ds, g(&speakers)) == kDS_OK);
    CHECK(speakers == kDefaultSpeakerConfig);
    IDirectSound_Release(ds);
}

TEST_CASE("an address xdsound did not create is refused instead of dereferenced") {
    KernelFixture f;
    uint32_t& junk = *static_cast<uint32_t*>(f.block.bytes(64));   // guest memory that is not a buffer
    DWORD status = 0;
    CHECK(IDirectSoundBuffer_GetStatus(test_support::GuestBlock::addr(&junk), g(&status)) == kDSErrInvalidCall);
    CHECK(IDirectSoundBuffer_GetStatus(0, g(&status)) == kDSErrInvalidCall);   // null
    // An address that was never in guest memory at all is looked up, not read.
    CHECK(IDirectSoundBuffer_GetStatus(0xDEADBEE0, g(&status)) == kDSErrInvalidCall);
    CHECK(IDirectSound_AddRef(0xDEADBEE0) == 0);
}

TEST_CASE("a DirectSound object and a buffer are 8-byte records in the pool on every host (spec M14-D4)") {
    KernelFixture f;
    const auto pool_in_use = [] { return xkrnl::detail::state().pool.bytes_in_use(); };
    // The game only holds the record (the magic and the reference count); vectors, maps and the mixer's state are host
    // state. The pool rounds a block up to 16 bytes (tests/xkrnl/test_pool_layout.cpp), so each is 0x10.
    const size_t base = pool_in_use();
    const xmem::GuestAddr ds = create_ds();
    CHECK(pool_in_use() - base == 0x10);
    const xmem::GuestAddr buf = create_buffer(f, ds, WAVEFORMATEX{1, 2, 44100, 176400, 4, 16, 0}, 0, 0);   // no data
    CHECK(pool_in_use() - base == 0x20);
    // The record is the guest's view: the magic, then a reference count of 1.
    CHECK(xmem::host<const DWORD>(buf)[1] == 1);
    CHECK(xmem::host<const DWORD>(ds)[1] == 1);
    CHECK(IDirectSoundBuffer_AddRef(buf) == 2);
    CHECK(xmem::host<const DWORD>(buf)[1] == 2);   // the count lives in the record
    CHECK(xdsound::detail::as_buffer(buf) != nullptr);      // and the host state is found again from the guest address
    CHECK(IDirectSoundBuffer_Release(buf) == 1);
    CHECK(IDirectSoundBuffer_Release(buf) == 0);
    CHECK(xdsound::detail::as_buffer(buf) == nullptr);      // gone with its record
    CHECK(IDirectSound_Release(ds) == 0);
    CHECK(pool_in_use() == base);                  // every block came back
}
