// The IDirectSoundBuffer functions (spec M3a §4.4). Arguments as notes §F records them.
#include <xkrnl/functions.h>
#include <xkrnl/log.h>

#include <algorithm>
#include <cstring>

#include <xmem/guest.h>

#include "kernel_memory.h"
#include "buffer.h"
#include "lock.h"
#include "mix_engine.h"
#include "spatial.h"
#include "clock.h"
#include "xdsound/xdsound.h"

namespace xdsound {
namespace {

using detail::Buffer;

// Every buffer function starts here: an unknown pointer is a guest bug, reported once and refused.
Buffer* checked(xmem::GuestAddr pointer, const char* function) {
    Buffer* b = detail::as_buffer(pointer);
    if (!b) xkrnl::warn_once(function, 0, "not a buffer xdsound created; DSERR_INVALIDCALL");
    return b;
}

void free_owned_data(Buffer& b) {
    if (b.owns_data) detail::contiguous_free(xmem::host<void>(b.data));
    b.data = 0;
    b.owns_data = false;
}

}  // namespace

DWORD XBOXAPI IDirectSoundBuffer_AddRef(xmem::GuestAddr p) {
    const detail::ApiLock lock;
    Buffer* b = checked(p, "IDirectSoundBuffer_AddRef");
    return b ? ++detail::record_of(*b).refcount : 0;
}

DWORD XBOXAPI IDirectSoundBuffer_Release(xmem::GuestAddr p) {
    const detail::ApiLock lock;
    Buffer* b = checked(p, "IDirectSoundBuffer_Release");
    if (!b) return 0;
    detail::BufferRecord& record = detail::record_of(*b);
    if (--record.refcount > 0) return record.refcount;
    detail::withdraw(*b);   // the mixer reads the data: take the voice out first (spec M6-D1)
    detail::unregister_buffer(*b);
    free_owned_data(*b);
    record.magic = 0;
    detail::buffer_table().remove(p);   // destroys the host state (b is gone from here on)
    detail::pool_free(&record);
    return 0;
}

HRESULT XBOXAPI IDirectSoundBuffer_Play(xmem::GuestAddr p, DWORD, DWORD, DWORD dwFlags) {
    const detail::ApiLock lock;
    Buffer* b = checked(p, "IDirectSoundBuffer_Play");
    if (!b) return kDSErrInvalidCall;
    detail::rebase(*b);
    if (b->position >= b->bytes) b->position = 0;   // replaying a finished one-shot starts over
    b->playing = true;
    b->looping = (dwFlags & kPlayLooping) != 0;
    detail::publish(*b);
    return kDS_OK;
}

HRESULT XBOXAPI IDirectSoundBuffer_Stop(xmem::GuestAddr p) {
    const detail::ApiLock lock;
    Buffer* b = checked(p, "IDirectSoundBuffer_Stop");
    if (!b) return kDSErrInvalidCall;
    detail::rebase(*b);   // freeze the cursor where it is
    b->playing = false;   // GetStatus reads 0 from now on (CRI polls for it, 0x00141689)
    detail::publish(*b);
    return kDS_OK;
}

HRESULT XBOXAPI IDirectSoundBuffer_GetStatus(xmem::GuestAddr p, xmem::GuestPtr<DWORD> pdwStatus) {
    const detail::ApiLock lock;
    Buffer* b = checked(p, "IDirectSoundBuffer_GetStatus");
    if (!b || !pdwStatus) return kDSErrInvalidCall;
    detail::update(*b);
    *pdwStatus = b->playing ? (kStatusPlaying | (b->looping ? kStatusLooping : 0)) : 0;
    return kDS_OK;
}

HRESULT XBOXAPI IDirectSoundBuffer_GetCurrentPosition(xmem::GuestAddr p, xmem::GuestPtr<DWORD> pdwPlayCursor,
                                                      xmem::GuestPtr<DWORD> pdwWriteCursor) {
    const detail::ApiLock lock;
    Buffer* b = checked(p, "IDirectSoundBuffer_GetCurrentPosition");
    if (!b) return kDSErrInvalidCall;
    const DWORD cursor = detail::update(*b);
    if (pdwPlayCursor) *pdwPlayCursor = cursor;
    if (pdwWriteCursor) *pdwWriteCursor = cursor;   // silent: nothing is ahead of the play cursor
    return kDS_OK;
}

HRESULT XBOXAPI IDirectSoundBuffer_SetCurrentPosition(xmem::GuestAddr p, DWORD dwNewPosition) {
    const detail::ApiLock lock;
    Buffer* b = checked(p, "IDirectSoundBuffer_SetCurrentPosition");
    if (!b) return kDSErrInvalidCall;
    b->position = std::min(dwNewPosition, b->bytes);
    b->position_time = detail::now();
    detail::publish(*b);
    return kDS_OK;
}

HRESULT XBOXAPI IDirectSoundBuffer_SetLoopRegion(xmem::GuestAddr p, DWORD dwLoopStart, DWORD dwLoopLength) {
    const detail::ApiLock lock;
    Buffer* b = checked(p, "IDirectSoundBuffer_SetLoopRegion");
    if (!b) return kDSErrInvalidCall;
    if (uint64_t(dwLoopStart) + dwLoopLength > b->bytes) {
        xkrnl::warn_once("IDirectSoundBuffer_SetLoopRegion", dwLoopStart, "region past the buffer's end; clamped");
        dwLoopStart = std::min(dwLoopStart, b->bytes);
        dwLoopLength = b->bytes - dwLoopStart;
    }
    detail::rebase(*b);
    b->loop_start = dwLoopStart;
    b->loop_length = dwLoopLength;
    detail::publish(*b);
    return kDS_OK;
}

HRESULT XBOXAPI IDirectSoundBuffer_SetFrequency(xmem::GuestAddr p, DWORD dwFrequency) {
    const detail::ApiLock lock;
    Buffer* b = checked(p, "IDirectSoundBuffer_SetFrequency");
    if (!b) return kDSErrInvalidCall;
    detail::rebase(*b);   // the cursor so far ran at the old rate
    b->frequency = dwFrequency;
    detail::publish(*b);
    return kDS_OK;
}

HRESULT XBOXAPI IDirectSoundBuffer_SetBufferData(xmem::GuestAddr p, xmem::GuestAddr pvBufferData, DWORD dwBufferBytes) {
    const detail::ApiLock lock;
    Buffer* b = checked(p, "IDirectSoundBuffer_SetBufferData");
    if (!b) return kDSErrInvalidCall;
    // The buffer plays from the game's memory directly (0x0016C7BA, 0x0016CD59): keep the pointer, do not copy.
    detail::withdraw(*b);   // before its old data is freed
    free_owned_data(*b);
    b->data = pvBufferData;   // a guest address: the game's own memory (spec M14-D3)
    b->bytes = dwBufferBytes;
    b->position = 0;
    b->position_time = detail::now();
    detail::publish(*b);
    return kDS_OK;
}

// The segments are returned as guest addresses into the buffer's data, through 4-byte guest slots (spec M14-D3).
HRESULT XBOXAPI IDirectSoundBuffer_Lock(xmem::GuestAddr p, DWORD dwOffset, DWORD dwBytes,
                                        xmem::GuestPtr<xmem::GuestAddr> pp1, xmem::GuestPtr<DWORD> pn1,
                                        xmem::GuestPtr<xmem::GuestAddr> pp2, xmem::GuestPtr<DWORD> pn2,
                                        DWORD dwFlags) {
    const detail::ApiLock lock;
    Buffer* b = checked(p, "IDirectSoundBuffer_Lock");
    if (!b || !pp1 || !pn1) return kDSErrInvalidCall;
    // The flags as CDirectSoundBuffer_Lock (0x0019ECF8) reads them.
    if (dwFlags & kLockEntireBuffer) {
        dwOffset = 0;
        dwBytes = b->bytes;
    } else if (dwFlags & kLockFromWriteCursor) {
        dwOffset = detail::update(*b);
    }
    if (b->bytes == 0 || dwOffset >= b->bytes) {
        *pp1 = 0;
        *pn1 = 0;
        if (pp2) *pp2 = 0;
        if (pn2) *pn2 = 0;
        return dwBytes == 0 ? kDS_OK : kDSErrInvalidCall;
    }
    dwBytes = std::min(dwBytes, b->bytes);
    const DWORD first = std::min(dwBytes, b->bytes - dwOffset);
    *pp1 = b->data + dwOffset;
    *pn1 = first;
    // The part past the end wraps to the start (CRI's ring buffer, 0x00141A82); without a second segment the lock
    // stops at the end of the buffer (the wrapper's whole-buffer lock passes NULL, 0x0016C8A9). The original only
    // fills the second segment when both its pointers are non-NULL; this one tolerates either being NULL.
    const DWORD rest = dwBytes - first;
    if (pp2) *pp2 = rest ? b->data : 0;
    if (pn2) *pn2 = rest;
    return kDS_OK;
}

HRESULT XBOXAPI IDirectSoundBuffer_SetVolume(xmem::GuestAddr p, LONG lVolume) {
    const detail::ApiLock lock;
    Buffer* b = checked(p, "IDirectSoundBuffer_SetVolume");
    if (!b) return kDSErrInvalidCall;
    b->volume = lVolume;
    detail::publish(*b);
    return kDS_OK;
}

HRESULT XBOXAPI IDirectSoundBuffer_SetHeadroom(xmem::GuestAddr p, DWORD dwHeadroom) {
    const detail::ApiLock lock;
    Buffer* b = checked(p, "IDirectSoundBuffer_SetHeadroom");
    if (!b) return kDSErrInvalidCall;
    b->headroom = dwHeadroom;
    detail::publish(*b);
    return kDS_OK;
}

// ---- Voice effects: not rendered (spec M6 §1: the game never calls them in the census) ----

HRESULT XBOXAPI IDirectSoundBuffer_SetLFO(xmem::GuestAddr p, xmem::GuestAddr) {
    const detail::ApiLock lock;
    if (!checked(p, "IDirectSoundBuffer_SetLFO")) return kDSErrInvalidCall;
    xkrnl::warn_once("IDirectSoundBuffer_SetLFO", 0, "LFOs are not rendered");
    return kDS_OK;
}

HRESULT XBOXAPI IDirectSoundBuffer_SetEG(xmem::GuestAddr p, xmem::GuestAddr) {
    const detail::ApiLock lock;
    if (!checked(p, "IDirectSoundBuffer_SetEG")) return kDSErrInvalidCall;
    xkrnl::warn_once("IDirectSoundBuffer_SetEG", 0, "envelope generators are not rendered");
    return kDS_OK;
}

HRESULT XBOXAPI IDirectSoundBuffer_SetFilter(xmem::GuestAddr p, xmem::GuestAddr) {
    const detail::ApiLock lock;
    if (!checked(p, "IDirectSoundBuffer_SetFilter")) return kDSErrInvalidCall;
    xkrnl::warn_once("IDirectSoundBuffer_SetFilter", 0, "voice filters are not rendered");
    return kDS_OK;
}

// No mixbins reach the census (spec M6 §1): every voice goes to the stereo pair.
HRESULT XBOXAPI IDirectSoundBuffer_SetMixBins(xmem::GuestAddr p, xmem::GuestAddr) {
    const detail::ApiLock lock;
    if (!checked(p, "IDirectSoundBuffer_SetMixBins")) return kDSErrInvalidCall;
    xkrnl::warn_once("IDirectSoundBuffer_SetMixBins", 0, "mixbins are not routed; the voice plays on the stereo pair");
    return kDS_OK;
}

// ---- 3D source parameters (spec M6-D6). dwApply & 1 (DS3D_DEFERRED) changes the source at
// CommitDeferredSettings; otherwise now, after the buffer's own pending settings are committed. ----

namespace {

// Applies `change` to buffer `p`'s 3D source; a buffer without DSBCAPS_CTRL3D takes the call and ignores it.
template <typename Change>
HRESULT change_source(xmem::GuestAddr p, const char* function, DWORD apply, Change change) {
    Buffer* b = checked(p, function);
    if (!b) return kDSErrInvalidCall;
    if (!b->is3d) return kDS_OK;
    change(detail::source_for(*b, apply));
    detail::after_3d_change(*b, apply);
    return kDS_OK;
}

// A 3D setter whose value the mixer does not use (velocity, cones, doppler, distance factor, I3DL2 source).
HRESULT accept_source_setting(xmem::GuestAddr p, const char* function) {
    return checked(p, function) ? kDS_OK : kDSErrInvalidCall;
}

}  // namespace

// DS3DBUFFER is 0x4C bytes as the game passes it (0x0016D62C copies 0x13 dwords). The original
// (CDirectSoundVoice_SetAllParameters, 0x0019F48B) reads it without checking dwSize, and so does this one.
HRESULT XBOXAPI IDirectSoundBuffer_SetAllParameters(xmem::GuestAddr p, xmem::GuestAddr pds3db, DWORD dwApply) {
    const detail::ApiLock lock;
    if (!pds3db) return kDSErrInvalidCall;   // the original would read through NULL
    detail::Ds3dBuffer in;
    std::memcpy(&in, xmem::host<const void>(pds3db), sizeof in);
    return change_source(p, "IDirectSoundBuffer_SetAllParameters", dwApply, [&](detail::Source3d& s) {
        s.position = in.vPosition;
        s.min_distance = in.flMinDistance;
        s.max_distance = in.flMaxDistance;
        s.mode = in.dwMode;
        s.rolloff = in.flRolloffFactor;
    });
}

HRESULT XBOXAPI IDirectSoundBuffer_SetConeAngles(xmem::GuestAddr p, DWORD, DWORD, DWORD) {
    const detail::ApiLock lock;
    return accept_source_setting(p, "IDirectSoundBuffer_SetConeAngles");
}

HRESULT XBOXAPI IDirectSoundBuffer_SetConeOrientation(xmem::GuestAddr p, float, float, float, DWORD) {
    const detail::ApiLock lock;
    return accept_source_setting(p, "IDirectSoundBuffer_SetConeOrientation");
}

HRESULT XBOXAPI IDirectSoundBuffer_SetConeOutsideVolume(xmem::GuestAddr p, LONG, DWORD) {
    const detail::ApiLock lock;
    return accept_source_setting(p, "IDirectSoundBuffer_SetConeOutsideVolume");
}

HRESULT XBOXAPI IDirectSoundBuffer_SetMaxDistance(xmem::GuestAddr p, float flMaxDistance, DWORD dwApply) {
    const detail::ApiLock lock;
    return change_source(p, "IDirectSoundBuffer_SetMaxDistance", dwApply,
                         [&](detail::Source3d& s) { s.max_distance = flMaxDistance; });
}

HRESULT XBOXAPI IDirectSoundBuffer_SetMinDistance(xmem::GuestAddr p, float flMinDistance, DWORD dwApply) {
    const detail::ApiLock lock;
    return change_source(p, "IDirectSoundBuffer_SetMinDistance", dwApply,
                         [&](detail::Source3d& s) { s.min_distance = flMinDistance; });
}

HRESULT XBOXAPI IDirectSoundBuffer_SetMode(xmem::GuestAddr p, DWORD dwMode, DWORD dwApply) {
    const detail::ApiLock lock;
    return change_source(p, "IDirectSoundBuffer_SetMode", dwApply, [&](detail::Source3d& s) { s.mode = dwMode; });
}

HRESULT XBOXAPI IDirectSoundBuffer_SetPosition(xmem::GuestAddr p, float x, float y, float z, DWORD dwApply) {
    const detail::ApiLock lock;
    return change_source(p, "IDirectSoundBuffer_SetPosition", dwApply,
                         [&](detail::Source3d& s) { s.position = {x, y, z}; });
}

HRESULT XBOXAPI IDirectSoundBuffer_SetVelocity(xmem::GuestAddr p, float, float, float, DWORD) {
    const detail::ApiLock lock;
    return accept_source_setting(p, "IDirectSoundBuffer_SetVelocity");
}

HRESULT XBOXAPI IDirectSoundBuffer_SetDistanceFactor(xmem::GuestAddr p, float, DWORD) {
    const detail::ApiLock lock;
    return accept_source_setting(p, "IDirectSoundBuffer_SetDistanceFactor");
}

HRESULT XBOXAPI IDirectSoundBuffer_SetDopplerFactor(xmem::GuestAddr p, float, DWORD) {
    const detail::ApiLock lock;
    return accept_source_setting(p, "IDirectSoundBuffer_SetDopplerFactor");
}

HRESULT XBOXAPI IDirectSoundBuffer_SetRolloffFactor(xmem::GuestAddr p, float flRolloffFactor, DWORD dwApply) {
    const detail::ApiLock lock;
    return change_source(p, "IDirectSoundBuffer_SetRolloffFactor", dwApply,
                         [&](detail::Source3d& s) { s.rolloff = flRolloffFactor; });
}

HRESULT XBOXAPI IDirectSoundBuffer_SetI3DL2Source(xmem::GuestAddr p, xmem::GuestAddr, DWORD) {
    const detail::ApiLock lock;
    if (!checked(p, "IDirectSoundBuffer_SetI3DL2Source")) return kDSErrInvalidCall;
    xkrnl::warn_once("IDirectSoundBuffer_SetI3DL2Source", 0, "I3DL2 reverb sends are not rendered");
    return kDS_OK;
}

}  // namespace xdsound
