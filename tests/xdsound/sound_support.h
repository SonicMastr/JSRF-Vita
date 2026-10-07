#pragma once
// What the xdsound tests share: DirectSound is called with guest addresses (spec M14-D3), so a test builds its
// descriptors in the fixture's guest memory and receives objects and buffers as guest addresses.
#include <doctest/doctest.h>
#include <xdsound/xdsound.h>
#include <xmem/guest.h>

#include "../xkrnl/kernel_fixture.h"

namespace sound_test {

// DirectSoundCreate: a new object, as its guest address (0 when the call failed).
inline xmem::GuestAddr create_ds() {
    xmem::GuestAddr ds = 0;
    REQUIRE(xdsound::DirectSoundCreate(0, g(&ds), 0) == xdsound::kDS_OK);
    return ds;
}

// A descriptor in guest memory (the library keeps reading the format after the call, so it must outlive it).
inline xmem::GuestPtr<const xdsound::DSBUFFERDESC> describe(KernelFixture& f, const xdsound::WAVEFORMATEX& wfx,
                                                            xdsound::DWORD flags, xdsound::DWORD bytes) {
    auto& format = f.block.object<xdsound::WAVEFORMATEX>(wfx);
    auto& desc = f.block.object<xdsound::DSBUFFERDESC>(
        xdsound::DSBUFFERDESC{0x18, flags, bytes, test_support::GuestBlock::addr(&format), 0, 0});
    return xmem::GuestPtr<const xdsound::DSBUFFERDESC>::from(&desc);
}

// CreateSoundBuffer: the new buffer's guest address (0 when the call failed, with `result` set).
inline xmem::GuestAddr create_buffer(KernelFixture& f, xmem::GuestAddr ds, const xdsound::WAVEFORMATEX& wfx,
                                     xdsound::DWORD flags, xdsound::DWORD bytes,
                                     xdsound::HRESULT* result = nullptr) {
    xmem::GuestAddr buffer = 0;
    const xdsound::HRESULT hr = xdsound::IDirectSound_CreateSoundBuffer(ds, describe(f, wfx, flags, bytes), g(&buffer), 0);
    if (result) *result = hr;
    else REQUIRE(hr == xdsound::kDS_OK);
    return buffer;
}

// GetStatus / GetCurrentPosition into locals.
inline xdsound::DWORD status_of(xmem::GuestAddr buffer) {
    xdsound::DWORD status = 0xFFFFFFFF;
    REQUIRE(xdsound::IDirectSoundBuffer_GetStatus(buffer, g(&status)) == xdsound::kDS_OK);
    return status;
}
inline xdsound::DWORD play_cursor_of(xmem::GuestAddr buffer) {
    xdsound::DWORD play = 0xFFFFFFFF;
    REQUIRE(xdsound::IDirectSoundBuffer_GetCurrentPosition(buffer, g(&play), 0) == xdsound::kDS_OK);
    return play;
}

}  // namespace sound_test
