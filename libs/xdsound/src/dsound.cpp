// The DirectSound object and what hangs off it: buffer creation, the effects image and effect parameters
// (spec M3a §4.4; notes §F). The game never reads inside these objects, so they are xdsound's own structures.
#include <xkrnl/functions.h>
#include <xkrnl/log.h>

#include <algorithm>
#include <cstring>
#include <map>
#include <new>
#include <vector>

#include "adpcm.h"
#include "buffer.h"
#include "lock.h"
#include "mix_engine.h"
#include "mixer.h"
#include "spatial.h"
#include "xdsound/xdsound.h"

namespace xdsound {

// GetSpeakerConfig (0x0019F040 -> CDirectSound_GetSpeakerConfig 0x0019E6BD) returns the object's field +8 masked with
// 0x7FFFFFFF. DirectSoundCreate's object setup (FUN_001A0053) fills that field from DAT_001BA048, which is 0xFFFFFFFF
// in the XBE image, so it falls back to xapi__FUN_00147378: ExQueryNonVolatileSetting(9 = XC_AUDIO_FLAGS), then
// HalBootSMCVideoMode (1 in our kernel, so neither special case applies). M2's setting table answers XC_AUDIO_FLAGS
// with 0 (stereo, ex_settings.cpp), so the original reports 0.
const DWORD kDefaultSpeakerConfig = 0;

namespace {

constexpr DWORD kDirectSoundMagic = 0x53445844;   // "XDDS"

// The idle numbers of the original's GetCaps (0x0019E64D): the first two come from the buffer manager built by
// FUN_001A1BE2, which stores 0xC0 free 2D voices at +0x290 and 0x40 free 3D voices at +0x292. The memory-allocated
// field is [0x001BA06C] + [0x001BA070], both zero in the XBE image. dwFreeBufferSGEs is the dword at +0x2B4, which no
// initialisation path I followed writes, so it reads 0 here (the game zeroes the structure before the call, 0x00168517).
constexpr DWORD kFree2DBuffers = 0xC0;
constexpr DWORD kFree3DBuffers = 0x40;

struct DirectSound {
    DWORD magic = kDirectSoundMagic;
    DWORD refcount = 1;
    std::vector<uint8_t> effects_image;
    // Effect parameter blocks by effect index. A write to [offset, offset+size) grows the block when it passes the end.
    std::map<DWORD, std::vector<uint8_t>> effect_parameters;
    // The image descriptor handed back by DownloadEffectsImage; the game never reads it (0x001681D9), but the
    // out-pointer must point at something real.
    void* image_desc = nullptr;
};

constexpr DWORD kImageDescBytes = 16;

DirectSound* checked_ds(void* pointer, const char* function) {
    auto* ds = static_cast<DirectSound*>(pointer);
    if (!ds || ds->magic != kDirectSoundMagic) {
        xkrnl::warn_once(function, 0, "not a DirectSound object xdsound created; DSERR_INVALIDCALL");
        return nullptr;
    }
    return ds;
}

// The listener settings the mixer does not use (velocity, doppler and distance factors; M6-D6): checked, then ignored.
HRESULT accept_listener_setting(void* pDS, const char* function) {
    return checked_ds(pDS, function) ? kDS_OK : kDSErrInvalidCall;
}

constexpr DWORD kCaps3d = 0x10;           // DSBCAPS_CTRL3D
// DSBCAPS_MIXIN (0x2000) and DSBCAPS_FXIN (0x80000): with CTRL3D, the flags that leave a voice's headroom at 0.
constexpr DWORD kCapsNoHeadroom = 0x82000;
// The headroom of every other voice, in millibels: the voice-settings init FUN_001A062A sets +0x20 to 600 unless the
// flags have 0x10 or 0x82000, and SetVolume (0x0019E90D) stores volume - headroom. Only CRI's music calls
// SetHeadroom (0 at 0x00141459), so a sound-bank effect plays 6 dB under its volume.
constexpr DWORD kDefaultHeadroom = 600;
constexpr LONG kReverbOff = -10000;       // DSI3DL2LISTENER lRoom at its minimum: no reverb

}  // namespace

HRESULT XBOXAPI DirectSoundCreate(const void*, void** ppDirectSound, void*) {
    const detail::ApiLock lock;
    if (!ppDirectSound) return kDSErrInvalidCall;
    void* memory = xkrnl::ExAllocatePool(sizeof(DirectSound));
    if (!memory) return kDSErrOutOfMemory;
    *ppDirectSound = new (memory) DirectSound();
    detail::start_mix_clock();   // when the host set outputs (spec M6-D2); once
    return kDS_OK;
}

DWORD XBOXAPI IDirectSound_AddRef(void* pDS) {
    const detail::ApiLock lock;
    DirectSound* ds = checked_ds(pDS, "IDirectSound_AddRef");
    return ds ? ++ds->refcount : 0;
}

DWORD XBOXAPI IDirectSound_Release(void* pDS) {
    const detail::ApiLock lock;
    DirectSound* ds = checked_ds(pDS, "IDirectSound_Release");
    if (!ds) return 0;
    if (--ds->refcount > 0) return ds->refcount;
    if (ds->image_desc) xkrnl::ExFreePool(ds->image_desc);
    ds->magic = 0;
    ds->~DirectSound();
    xkrnl::ExFreePool(ds);
    return 0;
}

HRESULT XBOXAPI IDirectSound_GetCaps(void* pDS, DSCAPS* pDSCaps) {
    const detail::ApiLock lock;
    if (!checked_ds(pDS, "IDirectSound_GetCaps") || !pDSCaps) return kDSErrInvalidCall;
    *pDSCaps = DSCAPS{kFree2DBuffers, kFree3DBuffers, 0, 0};
    return kDS_OK;
}

HRESULT XBOXAPI IDirectSound_GetSpeakerConfig(void* pDS, DWORD* pdwSpeakerConfig) {
    const detail::ApiLock lock;
    if (!checked_ds(pDS, "IDirectSound_GetSpeakerConfig") || !pdwSpeakerConfig) return kDSErrInvalidCall;
    *pdwSpeakerConfig = kDefaultSpeakerConfig;
    return kDS_OK;
}

HRESULT XBOXAPI IDirectSound_DownloadEffectsImage(void* pDS, const void* pvImageBuffer, DWORD dwImageSize, void*,
                                                  void** ppImageDesc) {
    const detail::ApiLock lock;
    DirectSound* ds = checked_ds(pDS, "IDirectSound_DownloadEffectsImage");
    if (!ds || !pvImageBuffer) return kDSErrInvalidCall;
    // The game frees its copy of dsstdfx.bin right after the call (0x001681D9-0x001681E6), so keep our own.
    const auto* bytes = static_cast<const uint8_t*>(pvImageBuffer);
    ds->effects_image.assign(bytes, bytes + dwImageSize);
    if (!ds->image_desc) {
        ds->image_desc = xkrnl::ExAllocatePool(kImageDescBytes);
        if (!ds->image_desc) return kDSErrOutOfMemory;
        std::memset(ds->image_desc, 0, kImageDescBytes);
    }
    if (ppImageDesc) *ppImageDesc = ds->image_desc;
    return kDS_OK;
}

HRESULT XBOXAPI IDirectSound_GetEffectData(void* pDS, DWORD dwEffectIndex, DWORD dwOffset, void* pvData,
                                           DWORD dwDataSize) {
    const detail::ApiLock lock;
    DirectSound* ds = checked_ds(pDS, "IDirectSound_GetEffectData");
    if (!ds || (!pvData && dwDataSize)) return kDSErrInvalidCall;
    auto* out = static_cast<uint8_t*>(pvData);
    std::memset(out, 0, dwDataSize);   // anything never written reads as zeros
    const auto it = ds->effect_parameters.find(dwEffectIndex);
    if (it != ds->effect_parameters.end() && dwOffset < it->second.size()) {
        const size_t available = it->second.size() - dwOffset;
        std::memcpy(out, it->second.data() + dwOffset, std::min<size_t>(available, dwDataSize));
    }
    return kDS_OK;
}

HRESULT XBOXAPI IDirectSound_SetEffectData(void* pDS, DWORD dwEffectIndex, DWORD dwOffset, const void* pvData,
                                           DWORD dwDataSize, DWORD) {
    const detail::ApiLock lock;
    DirectSound* ds = checked_ds(pDS, "IDirectSound_SetEffectData");
    if (!ds || (!pvData && dwDataSize)) return kDSErrInvalidCall;
    std::vector<uint8_t>& block = ds->effect_parameters[dwEffectIndex];
    const size_t end = size_t(dwOffset) + dwDataSize;
    if (block.size() < end) block.resize(end, 0);
    if (dwDataSize) std::memcpy(block.data() + dwOffset, pvData, dwDataSize);
    return kDS_OK;
}

HRESULT XBOXAPI IDirectSound_CommitDeferredSettings(void* pDS) {
    const detail::ApiLock lock;
    if (!checked_ds(pDS, "IDirectSound_CommitDeferredSettings")) return kDSErrInvalidCall;
    detail::commit_deferred();   // every DS3D_DEFERRED listener and buffer setting (spec M6-D6)
    return kDS_OK;
}

HRESULT XBOXAPI IDirectSound_CreateSoundBuffer(void* pDS, const DSBUFFERDESC* pdsbd, void** ppBuffer, void*) {
    const detail::ApiLock lock;
    if (!checked_ds(pDS, "IDirectSound_CreateSoundBuffer")) return kDSErrInvalidCall;
    if (!pdsbd || !pdsbd->lpwfxFormat || !ppBuffer) return kDSErrInvalidCall;
    void* memory = xkrnl::ExAllocatePool(sizeof(detail::Buffer));
    if (!memory) return kDSErrOutOfMemory;
    auto* buffer = new (memory) detail::Buffer();
    buffer->format = *pdsbd->lpwfxFormat;
    buffer->is3d = (pdsbd->dwFlags & kCaps3d) != 0;
    buffer->headroom = (pdsbd->dwFlags & (kCaps3d | kCapsNoHeadroom)) ? 0 : kDefaultHeadroom;
    if (pdsbd->dwBufferBytes != 0) {
        // Low memory, like every address the guest is given (AGENTS.md "Kernel rules"); 4 = PAGE_READWRITE.
        void* data = xkrnl::MmAllocateContiguousMemoryEx(pdsbd->dwBufferBytes, 0, 0x7FFFFFFF, 0x1000, 4);
        if (!data) {
            buffer->magic = 0;
            xkrnl::ExFreePool(buffer);
            return kDSErrOutOfMemory;
        }
        std::memset(data, 0, pdsbd->dwBufferBytes);
        buffer->data = static_cast<uint8_t*>(data);
        buffer->bytes = pdsbd->dwBufferBytes;
        buffer->owns_data = true;
    }
    *ppBuffer = buffer;
    detail::register_buffer(*buffer);
    // A format the mixer cannot read (M6-D4: PCM 8/16 or Xbox ADPCM, mono or stereo) keeps time but is silent.
    detail::VoiceState format;
    format.format_tag = buffer->format.wFormatTag;
    format.channels = buffer->format.nChannels;
    format.bits = buffer->format.wBitsPerSample;
    format.block_align = buffer->format.nBlockAlign;
    format.rate = buffer->format.nSamplesPerSec;
    if (!detail::mixable(format))
        xkrnl::warn_once("IDirectSound_CreateSoundBuffer", buffer->format.wFormatTag,
                         "a format the mixer cannot read; the buffer keeps time but is silent");
    return kDS_OK;
}

// ---- Listener settings (spec M6-D6) ----

namespace {

// The listener setters change the listener at CommitDeferredSettings (dwApply & 1, DS3D_DEFERRED) or now. An
// immediate change first commits the listener's own pending settings, as the original's CDirectSound does, then
// republishes every 3D buffer against it.
template <typename Change>
HRESULT change_listener(void* pDS, const char* function, DWORD apply, Change change) {
    if (!checked_ds(pDS, function)) return kDSErrInvalidCall;
    if (detail::is_deferred(apply)) {
        change(detail::pending_listener());
        detail::mark_listener_pending();
        return kDS_OK;
    }
    detail::commit_listener();
    change(detail::listener());
    detail::republish_3d();
    return kDS_OK;
}

}  // namespace

// DS3DLISTENER is 0x40 bytes as the game passes it (0x0016D440 copies 0x10 dwords). The original
// (CDirectSound_SetAllParameters, 0x001A016E) reads it without checking dwSize, and so does this one.
HRESULT XBOXAPI IDirectSound_SetAllParameters(void* pDS, const void* pListener, DWORD dwApply) {
    const detail::ApiLock lock;
    if (!pListener) return kDSErrInvalidCall;   // the original would read through NULL
    detail::Ds3dListener in;
    std::memcpy(&in, pListener, sizeof in);
    return change_listener(pDS, "IDirectSound_SetAllParameters", dwApply, [&](detail::Listener3d& l) {
        l.position = in.vPosition;
        l.front = in.vOrientFront;
        l.top = in.vOrientTop;
        l.rolloff = in.flRolloffFactor;
    });
}

HRESULT XBOXAPI IDirectSound_SetDistanceFactor(void* pDS, float, DWORD) {
    const detail::ApiLock lock;
    return accept_listener_setting(pDS, "IDirectSound_SetDistanceFactor");
}

HRESULT XBOXAPI IDirectSound_SetDopplerFactor(void* pDS, float, DWORD) {
    const detail::ApiLock lock;
    return accept_listener_setting(pDS, "IDirectSound_SetDopplerFactor");
}

HRESULT XBOXAPI IDirectSound_SetOrientation(void* pDS, float xFront, float yFront, float zFront, float xTop, float yTop,
                                            float zTop, DWORD dwApply) {
    const detail::ApiLock lock;
    return change_listener(pDS, "IDirectSound_SetOrientation", dwApply, [&](detail::Listener3d& l) {
        l.front = {xFront, yFront, zFront};
        l.top = {xTop, yTop, zTop};
    });
}

HRESULT XBOXAPI IDirectSound_SetPosition(void* pDS, float x, float y, float z, DWORD dwApply) {
    const detail::ApiLock lock;
    return change_listener(pDS, "IDirectSound_SetPosition", dwApply,
                           [&](detail::Listener3d& l) { l.position = {x, y, z}; });
}

HRESULT XBOXAPI IDirectSound_SetRolloffFactor(void* pDS, float flRolloffFactor, DWORD dwApply) {
    const detail::ApiLock lock;
    return change_listener(pDS, "IDirectSound_SetRolloffFactor", dwApply,
                           [&](detail::Listener3d& l) { l.rolloff = flRolloffFactor; });
}

HRESULT XBOXAPI IDirectSound_SetVelocity(void* pDS, float, float, float, DWORD) {
    const detail::ApiLock lock;
    return accept_listener_setting(pDS, "IDirectSound_SetVelocity");
}

HRESULT XBOXAPI IDirectSound_SetI3DL2Listener(void* pDS, const void* pListener, DWORD) {
    const detail::ApiLock lock;
    // Reverb is not rendered (spec M6 §1): every listener the census saw has lRoom (the first field) at -10000, off.
    LONG room = kReverbOff;
    if (pListener) std::memcpy(&room, pListener, sizeof room);
    if (room > kReverbOff)
        xkrnl::warn_once("IDirectSound_SetI3DL2Listener", DWORD(room), "I3DL2 reverb is not rendered");
    return accept_listener_setting(pDS, "IDirectSound_SetI3DL2Listener");
}

// Called every frame after CommitDeferredSettings (0x00168596): the DSP has no work to do here. It touches no state,
// so it takes no ApiLock (lock.h).
void XBOXAPI DirectSoundDoWork() {}

// DSOUND's internal init (0x0019E523, called once at 0x001684B7): it takes DSOUND's critical section and installs
// function pointers at 0x001BA080..0x001BA09C, none of which exists in this implementation. No state, no ApiLock.
void XBOXAPI dsound__FUN_0019E523() {}

}  // namespace xdsound
