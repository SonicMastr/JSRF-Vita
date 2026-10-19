#pragma once
// xdsound: DirectSound (spec M3a §4.4, M6). Every buffer keeps time with a play cursor on the kernel's clock, and a
// mixer renders the playing buffers into 48 kHz stereo for the host's audio outputs.
#include <xkrnl/latency.h>
#include <xkrnl/xdk_replacement.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "xdsound/dsound_types.h"

struct xplat_placement;   // xplat/xplat.h: a thread's placement (spec M18-D5)

namespace xdsound {

const std::vector<xkrnl::XdkReplacement>& replacements();

// What GetSpeakerConfig reports (plan Task 10 Step 1: the original's answer for XC_AUDIO_FLAGS = 0).
extern const DWORD kDefaultSpeakerConfig;

// ---- Audio output (spec M6-D2, D7) ----

// Where the mix clock sends the mixed audio: 48000 Hz stereo, 16-bit interleaved. write() runs on the mix clock's DPC
// (DISPATCH_LEVEL: the timer/DPC thread, or the run token's holder in deterministic mode), so it must not wait long
// and must not call guest code.
class AudioOutput {
public:
    virtual ~AudioOutput() = default;
    virtual void write(const int16_t* frames, uint32_t count) = 0;
    virtual void flush() {}
    // Frames written but not yet played (a device's queue); 0 for a file.
    virtual uint32_t queued_frames() const { return 0; }
    // Spec M18-D5: how often the device asked for more audio than was queued, once it had played for 2 s
    // (xplat_audio_underruns); 0 for a file.
    virtual uint64_t underruns() const { return 0; }
    // Spec M18-D5: the placement a device's own playback thread gives itself at its next callback
    // (xplat_audio_set_role_priority), and whether that thread has called yet (xplat_audio_first_callback_seen). A file
    // has no thread: nothing to place, and nothing to wait for.
    virtual void place_thread(const xplat_placement&) {}
    virtual bool thread_started() const { return true; }
};

// ---- Audio counters (spec M18-D5, committed in T0a; the hosts log them, host_common/audio_stats.h) ----

// How late each mix clock DPC ran after its 10 ms boundary, over the run; `over` counts the ticks later than 10 ms.
xkrnl::LatencySummary mix_tick_lateness();
// The outputs' underruns, summed (AudioOutput::underruns).
uint64_t audio_underruns();

// The outputs, set once by the host before the game starts; they must live until the process ends. Once they are set
// (even to none: --mute without --audio-dump), DirectSoundCreate starts the mix clock, so a run has the same kernel
// timers with or without sound and deterministic runs stay comparable (spec M6-D2).
void set_outputs(std::vector<AudioOutput*> outputs);
// Flushes every output (the WAV dump's tail and sizes); the host calls it before the process ends. Best effort: it
// does nothing while the mix clock is rendering.
void flush_outputs();
// A WAV file of everything mixed (--audio-dump, spec M6 criterion 3); nullptr with `err` when it cannot be created.
std::unique_ptr<AudioOutput> open_wav_output(const std::string& path, std::string& err);
// The default playback device (M6-D7), with its name; nullptr with `err` when there is none. `driver` picks the
// platform's audio driver ("dummy" in tests), nullptr for the default.
std::unique_ptr<AudioOutput> open_device_output(std::string& name, std::string& err, const char* driver = nullptr);

// The functions below are what the game calls, so they take and give guest addresses (spec M14-D3): a typed pointer is
// an xmem::GuestPtr<T>, an out-slot for a pointer is a GuestPtr<GuestAddr> (a 4-byte guest slot), and the opaque ones
// (the DirectSound object or buffer, a data block, a settings structure) are an xmem::GuestAddr.
// ---- The DirectSound object (dsound.cpp) ----
HRESULT XBOXAPI DirectSoundCreate(xmem::GuestAddr pguidDeviceId, xmem::GuestPtr<xmem::GuestAddr> ppDirectSound,
                                       xmem::GuestAddr pUnkOuter);   // RET 0xC
DWORD XBOXAPI IDirectSound_AddRef(xmem::GuestAddr pDS);   // RET 4
DWORD XBOXAPI IDirectSound_Release(xmem::GuestAddr pDS);   // RET 4
HRESULT XBOXAPI IDirectSound_GetCaps(xmem::GuestAddr pDS, xmem::GuestPtr<DSCAPS> pDSCaps);   // RET 8
HRESULT XBOXAPI IDirectSound_GetSpeakerConfig(xmem::GuestAddr pDS, xmem::GuestPtr<DWORD> pdwSpeakerConfig);   // RET 8
HRESULT XBOXAPI IDirectSound_DownloadEffectsImage(xmem::GuestAddr pDS, xmem::GuestAddr pvImageBuffer, DWORD dwImageSize,
                                                  xmem::GuestAddr pImageLoc,
                                                  xmem::GuestPtr<xmem::GuestAddr> ppImageDesc);   // RET 0x14
HRESULT XBOXAPI IDirectSound_GetEffectData(xmem::GuestAddr pDS, DWORD dwEffectIndex, DWORD dwOffset,
                                           xmem::GuestAddr pvData,
                                           DWORD dwDataSize);   // RET 0x14
HRESULT XBOXAPI IDirectSound_SetEffectData(xmem::GuestAddr pDS, DWORD dwEffectIndex, DWORD dwOffset,
                                           xmem::GuestAddr pvData,
                                           DWORD dwDataSize, DWORD dwApply);   // RET 0x18
HRESULT XBOXAPI IDirectSound_CommitDeferredSettings(xmem::GuestAddr pDS);   // RET 4
HRESULT XBOXAPI IDirectSound_CreateSoundBuffer(xmem::GuestAddr pDS, xmem::GuestPtr<const DSBUFFERDESC> pdsbd,
                                               xmem::GuestPtr<xmem::GuestAddr> ppBuffer,
                                               xmem::GuestAddr pUnkOuter);   // RET 0x10
// Listener (3D) settings (spec M6-D6): position, orientation, rolloff and their deferred forms are applied; velocity,
// doppler and distance factors are accepted and change nothing; I3DL2 reverb is not rendered.
HRESULT XBOXAPI IDirectSound_SetAllParameters(xmem::GuestAddr pDS, xmem::GuestAddr pListener,
                                              DWORD dwApply);   // RET 0xC
HRESULT XBOXAPI IDirectSound_SetDistanceFactor(xmem::GuestAddr pDS, float flDistanceFactor, DWORD dwApply);   // RET 0xC
HRESULT XBOXAPI IDirectSound_SetDopplerFactor(xmem::GuestAddr pDS, float flDopplerFactor, DWORD dwApply);   // RET 0xC
HRESULT XBOXAPI IDirectSound_SetOrientation(xmem::GuestAddr pDS, float xFront, float yFront, float zFront, float xTop,
                                            float yTop, float zTop, DWORD dwApply);   // RET 0x20
HRESULT XBOXAPI IDirectSound_SetPosition(xmem::GuestAddr pDS, float x, float y, float z, DWORD dwApply);   // RET 0x14
HRESULT XBOXAPI IDirectSound_SetRolloffFactor(xmem::GuestAddr pDS, float flRolloffFactor, DWORD dwApply);   // RET 0xC
HRESULT XBOXAPI IDirectSound_SetVelocity(xmem::GuestAddr pDS, float x, float y, float z, DWORD dwApply);   // RET 0x14
HRESULT XBOXAPI IDirectSound_SetI3DL2Listener(xmem::GuestAddr pDS, xmem::GuestAddr pListener,
                                              DWORD dwApply);   // RET 0xC
void XBOXAPI DirectSoundDoWork();   // RET 0
void XBOXAPI dsound__FUN_0019E523();   // DSOUND's internal init (installs hooks); nothing to do here, RET 0

// ---- Buffers (buffer_api.cpp) ----
DWORD XBOXAPI IDirectSoundBuffer_AddRef(xmem::GuestAddr pBuffer);   // RET 4
DWORD XBOXAPI IDirectSoundBuffer_Release(xmem::GuestAddr pBuffer);   // RET 4
HRESULT XBOXAPI IDirectSoundBuffer_SetVolume(xmem::GuestAddr pBuffer, LONG lVolume);   // RET 8
HRESULT XBOXAPI IDirectSoundBuffer_SetLFO(xmem::GuestAddr pBuffer, xmem::GuestAddr pLFODesc);   // RET 8
HRESULT XBOXAPI IDirectSoundBuffer_SetEG(xmem::GuestAddr pBuffer, xmem::GuestAddr pEnvelopeDesc);   // RET 8
HRESULT XBOXAPI IDirectSoundBuffer_SetFilter(xmem::GuestAddr pBuffer, xmem::GuestAddr pFilterDesc);   // RET 8
HRESULT XBOXAPI IDirectSoundBuffer_SetHeadroom(xmem::GuestAddr pBuffer, DWORD dwHeadroom);   // RET 8
HRESULT XBOXAPI IDirectSoundBuffer_SetMixBins(xmem::GuestAddr pBuffer, xmem::GuestAddr pMixBins);   // RET 8
HRESULT XBOXAPI IDirectSoundBuffer_Play(xmem::GuestAddr pBuffer, DWORD dwReserved1, DWORD dwReserved2,
                                        DWORD dwFlags);   // RET 0x10
HRESULT XBOXAPI IDirectSoundBuffer_Stop(xmem::GuestAddr pBuffer);   // RET 4
HRESULT XBOXAPI IDirectSoundBuffer_SetLoopRegion(xmem::GuestAddr pBuffer, DWORD dwLoopStart,
                                                 DWORD dwLoopLength); // RET 0xC
HRESULT XBOXAPI IDirectSoundBuffer_GetStatus(xmem::GuestAddr pBuffer, xmem::GuestPtr<DWORD> pdwStatus);   // RET 8
HRESULT XBOXAPI IDirectSoundBuffer_GetCurrentPosition(xmem::GuestAddr pBuffer, xmem::GuestPtr<DWORD> pdwPlayCursor,
                                                      xmem::GuestPtr<DWORD> pdwWriteCursor);   // RET 0xC
HRESULT XBOXAPI IDirectSoundBuffer_SetCurrentPosition(xmem::GuestAddr pBuffer, DWORD dwNewPosition);   // RET 8
HRESULT XBOXAPI IDirectSoundBuffer_Lock(xmem::GuestAddr pBuffer, DWORD dwOffset, DWORD dwBytes,
                                        xmem::GuestPtr<xmem::GuestAddr> ppvAudioPtr1,
                                        xmem::GuestPtr<DWORD> pdwAudioBytes1,
                                        xmem::GuestPtr<xmem::GuestAddr> ppvAudioPtr2,
                                        xmem::GuestPtr<DWORD> pdwAudioBytes2,
                                        DWORD dwFlags);   // RET 0x20
HRESULT XBOXAPI IDirectSoundBuffer_SetFrequency(xmem::GuestAddr pBuffer, DWORD dwFrequency);   // RET 8
HRESULT XBOXAPI IDirectSoundBuffer_SetBufferData(xmem::GuestAddr pBuffer, xmem::GuestAddr pvBufferData,
                                                 DWORD dwBufferBytes);   // RET 0xC
// 3D source parameters (spec M6-D6): position, minimum and maximum distance, mode and rolloff are applied; cones,
// velocity, doppler and distance factors and the I3DL2 source are accepted and change nothing.
HRESULT XBOXAPI IDirectSoundBuffer_SetAllParameters(xmem::GuestAddr pBuffer, xmem::GuestAddr pds3db,
                                                    DWORD dwApply);   // RET 0xC
HRESULT XBOXAPI IDirectSoundBuffer_SetConeAngles(xmem::GuestAddr pBuffer, DWORD dwInside, DWORD dwOutside,
                                                 DWORD dwApply);   // RET 0x10
HRESULT XBOXAPI IDirectSoundBuffer_SetConeOrientation(xmem::GuestAddr pBuffer, float x, float y, float z,
                                                      DWORD dwApply);   // RET 0x14
HRESULT XBOXAPI IDirectSoundBuffer_SetConeOutsideVolume(xmem::GuestAddr pBuffer, LONG lConeOutsideVolume,
                                                        DWORD dwApply);   // RET 0xC
HRESULT XBOXAPI IDirectSoundBuffer_SetMaxDistance(xmem::GuestAddr pBuffer, float flMaxDistance,
                                                  DWORD dwApply);   // RET 0xC
HRESULT XBOXAPI IDirectSoundBuffer_SetMinDistance(xmem::GuestAddr pBuffer, float flMinDistance,
                                                  DWORD dwApply);   // RET 0xC
HRESULT XBOXAPI IDirectSoundBuffer_SetMode(xmem::GuestAddr pBuffer, DWORD dwMode, DWORD dwApply);   // RET 0xC
HRESULT XBOXAPI IDirectSoundBuffer_SetPosition(xmem::GuestAddr pBuffer, float x, float y, float z,
                                               DWORD dwApply);   // RET 0x14
HRESULT XBOXAPI IDirectSoundBuffer_SetVelocity(xmem::GuestAddr pBuffer, float x, float y, float z,
                                               DWORD dwApply);   // RET 0x14
HRESULT XBOXAPI IDirectSoundBuffer_SetDistanceFactor(xmem::GuestAddr pBuffer, float flDistanceFactor,
                                                     DWORD dwApply);   // RET 0xC
HRESULT XBOXAPI IDirectSoundBuffer_SetDopplerFactor(xmem::GuestAddr pBuffer, float flDopplerFactor,
                                                    DWORD dwApply);   // RET 0xC
HRESULT XBOXAPI IDirectSoundBuffer_SetRolloffFactor(xmem::GuestAddr pBuffer, float flRolloffFactor,
                                                    DWORD dwApply);   // RET 0xC
HRESULT XBOXAPI IDirectSoundBuffer_SetI3DL2Source(xmem::GuestAddr pBuffer, xmem::GuestAddr pds3db,
                                                  DWORD dwApply);   // RET 0xC

}  // namespace xdsound
