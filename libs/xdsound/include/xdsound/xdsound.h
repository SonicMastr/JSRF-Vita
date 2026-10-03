#pragma once
// xdsound: silent DirectSound (spec M3a §4.4). Every buffer keeps time as if it were playing; nothing is mixed or heard
// (audio output is milestone M6).
#include <xkrnl/xdk_replacement.h>

#include <vector>

#include "xdsound/dsound_types.h"

namespace xdsound {

const std::vector<xkrnl::XdkReplacement>& replacements();

// What GetSpeakerConfig reports (plan Task 10 Step 1: the original's answer for XC_AUDIO_FLAGS = 0).
extern const DWORD kDefaultSpeakerConfig;

// ---- The DirectSound object (dsound.cpp) ----
HRESULT XBOXAPI DirectSoundCreate(const void* pguidDeviceId, void** ppDirectSound, void* pUnkOuter);   // RET 0xC
DWORD XBOXAPI IDirectSound_AddRef(void* pDS);                                                           // RET 4
DWORD XBOXAPI IDirectSound_Release(void* pDS);                                                          // RET 4
HRESULT XBOXAPI IDirectSound_GetCaps(void* pDS, DSCAPS* pDSCaps);                                       // RET 8
HRESULT XBOXAPI IDirectSound_GetSpeakerConfig(void* pDS, DWORD* pdwSpeakerConfig);                      // RET 8
HRESULT XBOXAPI IDirectSound_DownloadEffectsImage(void* pDS, const void* pvImageBuffer, DWORD dwImageSize,
                                                  void* pImageLoc, void** ppImageDesc);                 // RET 0x14
HRESULT XBOXAPI IDirectSound_GetEffectData(void* pDS, DWORD dwEffectIndex, DWORD dwOffset, void* pvData,
                                           DWORD dwDataSize);                                           // RET 0x14
HRESULT XBOXAPI IDirectSound_SetEffectData(void* pDS, DWORD dwEffectIndex, DWORD dwOffset, const void* pvData,
                                           DWORD dwDataSize, DWORD dwApply);                            // RET 0x18
HRESULT XBOXAPI IDirectSound_CommitDeferredSettings(void* pDS);                                         // RET 4
HRESULT XBOXAPI IDirectSound_CreateSoundBuffer(void* pDS, const DSBUFFERDESC* pdsbd, void** ppBuffer,
                                               void* pUnkOuter);                                        // RET 0x10
// Listener (3D) settings: accepted and ignored in M3a, nothing is spatialised.
HRESULT XBOXAPI IDirectSound_SetAllParameters(void* pDS, const void* pListener, DWORD dwApply);         // RET 0xC
HRESULT XBOXAPI IDirectSound_SetDistanceFactor(void* pDS, float flDistanceFactor, DWORD dwApply);       // RET 0xC
HRESULT XBOXAPI IDirectSound_SetDopplerFactor(void* pDS, float flDopplerFactor, DWORD dwApply);         // RET 0xC
HRESULT XBOXAPI IDirectSound_SetOrientation(void* pDS, float xFront, float yFront, float zFront, float xTop,
                                            float yTop, float zTop, DWORD dwApply);                     // RET 0x20
HRESULT XBOXAPI IDirectSound_SetPosition(void* pDS, float x, float y, float z, DWORD dwApply);          // RET 0x14
HRESULT XBOXAPI IDirectSound_SetRolloffFactor(void* pDS, float flRolloffFactor, DWORD dwApply);         // RET 0xC
HRESULT XBOXAPI IDirectSound_SetVelocity(void* pDS, float x, float y, float z, DWORD dwApply);          // RET 0x14
HRESULT XBOXAPI IDirectSound_SetI3DL2Listener(void* pDS, const void* pListener, DWORD dwApply);         // RET 0xC
void XBOXAPI DirectSoundDoWork();                                                                       // RET 0
void XBOXAPI dsound__FUN_0019E523();   // DSOUND's internal init (installs hooks); nothing to do here, RET 0

// ---- Buffers (buffer_api.cpp) ----
DWORD XBOXAPI IDirectSoundBuffer_AddRef(void* pBuffer);                                                 // RET 4
DWORD XBOXAPI IDirectSoundBuffer_Release(void* pBuffer);                                                // RET 4
HRESULT XBOXAPI IDirectSoundBuffer_SetVolume(void* pBuffer, LONG lVolume);                              // RET 8
HRESULT XBOXAPI IDirectSoundBuffer_SetLFO(void* pBuffer, const void* pLFODesc);                         // RET 8
HRESULT XBOXAPI IDirectSoundBuffer_SetEG(void* pBuffer, const void* pEnvelopeDesc);                     // RET 8
HRESULT XBOXAPI IDirectSoundBuffer_SetFilter(void* pBuffer, const void* pFilterDesc);                   // RET 8
HRESULT XBOXAPI IDirectSoundBuffer_SetHeadroom(void* pBuffer, DWORD dwHeadroom);                        // RET 8
HRESULT XBOXAPI IDirectSoundBuffer_SetMixBins(void* pBuffer, const void* pMixBins);                     // RET 8
HRESULT XBOXAPI IDirectSoundBuffer_Play(void* pBuffer, DWORD dwReserved1, DWORD dwReserved2,
                                        DWORD dwFlags);                                                 // RET 0x10
HRESULT XBOXAPI IDirectSoundBuffer_Stop(void* pBuffer);                                                 // RET 4
HRESULT XBOXAPI IDirectSoundBuffer_SetLoopRegion(void* pBuffer, DWORD dwLoopStart, DWORD dwLoopLength); // RET 0xC
HRESULT XBOXAPI IDirectSoundBuffer_GetStatus(void* pBuffer, DWORD* pdwStatus);                          // RET 8
HRESULT XBOXAPI IDirectSoundBuffer_GetCurrentPosition(void* pBuffer, DWORD* pdwPlayCursor,
                                                      DWORD* pdwWriteCursor);                           // RET 0xC
HRESULT XBOXAPI IDirectSoundBuffer_SetCurrentPosition(void* pBuffer, DWORD dwNewPosition);              // RET 8
HRESULT XBOXAPI IDirectSoundBuffer_Lock(void* pBuffer, DWORD dwOffset, DWORD dwBytes, void** ppvAudioPtr1,
                                        DWORD* pdwAudioBytes1, void** ppvAudioPtr2, DWORD* pdwAudioBytes2,
                                        DWORD dwFlags);                                                 // RET 0x20
HRESULT XBOXAPI IDirectSoundBuffer_SetFrequency(void* pBuffer, DWORD dwFrequency);                      // RET 8
HRESULT XBOXAPI IDirectSoundBuffer_SetBufferData(void* pBuffer, void* pvBufferData,
                                                 DWORD dwBufferBytes);                                  // RET 0xC
// 3D source parameters: accepted and ignored in M3a (nothing is spatialised).
HRESULT XBOXAPI IDirectSoundBuffer_SetAllParameters(void* pBuffer, const void* pds3db, DWORD dwApply);  // RET 0xC
HRESULT XBOXAPI IDirectSoundBuffer_SetConeAngles(void* pBuffer, DWORD dwInside, DWORD dwOutside,
                                                 DWORD dwApply);                                        // RET 0x10
HRESULT XBOXAPI IDirectSoundBuffer_SetConeOrientation(void* pBuffer, float x, float y, float z,
                                                      DWORD dwApply);                                   // RET 0x14
HRESULT XBOXAPI IDirectSoundBuffer_SetConeOutsideVolume(void* pBuffer, LONG lConeOutsideVolume,
                                                        DWORD dwApply);                                 // RET 0xC
HRESULT XBOXAPI IDirectSoundBuffer_SetMaxDistance(void* pBuffer, float flMaxDistance, DWORD dwApply);   // RET 0xC
HRESULT XBOXAPI IDirectSoundBuffer_SetMinDistance(void* pBuffer, float flMinDistance, DWORD dwApply);   // RET 0xC
HRESULT XBOXAPI IDirectSoundBuffer_SetMode(void* pBuffer, DWORD dwMode, DWORD dwApply);                 // RET 0xC
HRESULT XBOXAPI IDirectSoundBuffer_SetPosition(void* pBuffer, float x, float y, float z,
                                               DWORD dwApply);                                          // RET 0x14
HRESULT XBOXAPI IDirectSoundBuffer_SetVelocity(void* pBuffer, float x, float y, float z,
                                               DWORD dwApply);                                          // RET 0x14
HRESULT XBOXAPI IDirectSoundBuffer_SetDistanceFactor(void* pBuffer, float flDistanceFactor,
                                                     DWORD dwApply);                                    // RET 0xC
HRESULT XBOXAPI IDirectSoundBuffer_SetDopplerFactor(void* pBuffer, float flDopplerFactor,
                                                    DWORD dwApply);                                     // RET 0xC
HRESULT XBOXAPI IDirectSoundBuffer_SetRolloffFactor(void* pBuffer, float flRolloffFactor,
                                                    DWORD dwApply);                                     // RET 0xC
HRESULT XBOXAPI IDirectSoundBuffer_SetI3DL2Source(void* pBuffer, const void* pds3db, DWORD dwApply);    // RET 0xC

}  // namespace xdsound
