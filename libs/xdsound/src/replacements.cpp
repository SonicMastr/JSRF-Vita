// The DirectSound functions xdsound replaces, named as in symbols/xdk.csv. All 50 are stdcall (plan Task 1, notes §1).
// The three redirect=no stubs (IDirectSoundBuffer_Unlock, dsound__FUN_0019E4BC, dsound__FUN_0019E4C1: XOR EAX,EAX; RET n)
// are not registered: they run natively.
#include "xdsound/xdsound.h"

namespace xdsound {
const std::vector<xkrnl::XdkReplacement>& replacements() {
    static const std::vector<xkrnl::XdkReplacement> list = {
        // The DirectSound object (dsound.cpp)
        xkrnl::xdk_row<&DirectSoundCreate, xkrnl::CallConv::Stdcall>("DirectSoundCreate"),
        xkrnl::xdk_row<&IDirectSound_AddRef, xkrnl::CallConv::Stdcall>("IDirectSound_AddRef"),
        xkrnl::xdk_row<&IDirectSound_Release, xkrnl::CallConv::Stdcall>("IDirectSound_Release"),
        xkrnl::xdk_row<&IDirectSound_GetCaps, xkrnl::CallConv::Stdcall>("IDirectSound_GetCaps"),
        xkrnl::xdk_row<&IDirectSound_GetSpeakerConfig, xkrnl::CallConv::Stdcall>("IDirectSound_GetSpeakerConfig"),
        xkrnl::xdk_row<&IDirectSound_DownloadEffectsImage, xkrnl::CallConv::Stdcall>("IDirectSound_DownloadEffectsImage"),
        xkrnl::xdk_row<&IDirectSound_GetEffectData, xkrnl::CallConv::Stdcall>("IDirectSound_GetEffectData"),
        xkrnl::xdk_row<&IDirectSound_SetEffectData, xkrnl::CallConv::Stdcall>("IDirectSound_SetEffectData"),
        xkrnl::xdk_row<&IDirectSound_CommitDeferredSettings, xkrnl::CallConv::Stdcall>("IDirectSound_CommitDeferredSettings"),
        xkrnl::xdk_row<&IDirectSound_CreateSoundBuffer, xkrnl::CallConv::Stdcall>("IDirectSound_CreateSoundBuffer"),
        xkrnl::xdk_row<&IDirectSound_SetAllParameters, xkrnl::CallConv::Stdcall>("IDirectSound_SetAllParameters"),
        xkrnl::xdk_row<&IDirectSound_SetDistanceFactor, xkrnl::CallConv::Stdcall>("IDirectSound_SetDistanceFactor"),
        xkrnl::xdk_row<&IDirectSound_SetDopplerFactor, xkrnl::CallConv::Stdcall>("IDirectSound_SetDopplerFactor"),
        xkrnl::xdk_row<&IDirectSound_SetOrientation, xkrnl::CallConv::Stdcall>("IDirectSound_SetOrientation"),
        xkrnl::xdk_row<&IDirectSound_SetPosition, xkrnl::CallConv::Stdcall>("IDirectSound_SetPosition"),
        xkrnl::xdk_row<&IDirectSound_SetRolloffFactor, xkrnl::CallConv::Stdcall>("IDirectSound_SetRolloffFactor"),
        xkrnl::xdk_row<&IDirectSound_SetVelocity, xkrnl::CallConv::Stdcall>("IDirectSound_SetVelocity"),
        xkrnl::xdk_row<&IDirectSound_SetI3DL2Listener, xkrnl::CallConv::Stdcall>("IDirectSound_SetI3DL2Listener"),
        xkrnl::xdk_row<&DirectSoundDoWork, xkrnl::CallConv::Stdcall>("DirectSoundDoWork"),
        xkrnl::xdk_row<&dsound__FUN_0019E523, xkrnl::CallConv::Stdcall>("dsound__FUN_0019E523"),
        // Buffers (buffer_api.cpp)
        xkrnl::xdk_row<&IDirectSoundBuffer_AddRef, xkrnl::CallConv::Stdcall>("IDirectSoundBuffer_AddRef"),
        xkrnl::xdk_row<&IDirectSoundBuffer_Release, xkrnl::CallConv::Stdcall>("IDirectSoundBuffer_Release"),
        xkrnl::xdk_row<&IDirectSoundBuffer_SetVolume, xkrnl::CallConv::Stdcall>("IDirectSoundBuffer_SetVolume"),
        xkrnl::xdk_row<&IDirectSoundBuffer_SetLFO, xkrnl::CallConv::Stdcall>("IDirectSoundBuffer_SetLFO"),
        xkrnl::xdk_row<&IDirectSoundBuffer_SetEG, xkrnl::CallConv::Stdcall>("IDirectSoundBuffer_SetEG"),
        xkrnl::xdk_row<&IDirectSoundBuffer_SetFilter, xkrnl::CallConv::Stdcall>("IDirectSoundBuffer_SetFilter"),
        xkrnl::xdk_row<&IDirectSoundBuffer_SetHeadroom, xkrnl::CallConv::Stdcall>("IDirectSoundBuffer_SetHeadroom"),
        xkrnl::xdk_row<&IDirectSoundBuffer_SetMixBins, xkrnl::CallConv::Stdcall>("IDirectSoundBuffer_SetMixBins"),
        xkrnl::xdk_row<&IDirectSoundBuffer_Play, xkrnl::CallConv::Stdcall>("IDirectSoundBuffer_Play"),
        xkrnl::xdk_row<&IDirectSoundBuffer_Stop, xkrnl::CallConv::Stdcall>("IDirectSoundBuffer_Stop"),
        xkrnl::xdk_row<&IDirectSoundBuffer_SetLoopRegion, xkrnl::CallConv::Stdcall>("IDirectSoundBuffer_SetLoopRegion"),
        xkrnl::xdk_row<&IDirectSoundBuffer_GetStatus, xkrnl::CallConv::Stdcall>("IDirectSoundBuffer_GetStatus"),
        xkrnl::xdk_row<&IDirectSoundBuffer_GetCurrentPosition, xkrnl::CallConv::Stdcall>("IDirectSoundBuffer_GetCurrentPosition"),
        xkrnl::xdk_row<&IDirectSoundBuffer_SetCurrentPosition, xkrnl::CallConv::Stdcall>("IDirectSoundBuffer_SetCurrentPosition"),
        xkrnl::xdk_row<&IDirectSoundBuffer_Lock, xkrnl::CallConv::Stdcall>("IDirectSoundBuffer_Lock"),
        xkrnl::xdk_row<&IDirectSoundBuffer_SetFrequency, xkrnl::CallConv::Stdcall>("IDirectSoundBuffer_SetFrequency"),
        xkrnl::xdk_row<&IDirectSoundBuffer_SetBufferData, xkrnl::CallConv::Stdcall>("IDirectSoundBuffer_SetBufferData"),
        xkrnl::xdk_row<&IDirectSoundBuffer_SetAllParameters, xkrnl::CallConv::Stdcall>("IDirectSoundBuffer_SetAllParameters"),
        xkrnl::xdk_row<&IDirectSoundBuffer_SetConeAngles, xkrnl::CallConv::Stdcall>("IDirectSoundBuffer_SetConeAngles"),
        xkrnl::xdk_row<&IDirectSoundBuffer_SetConeOrientation, xkrnl::CallConv::Stdcall>("IDirectSoundBuffer_SetConeOrientation"),
        xkrnl::xdk_row<&IDirectSoundBuffer_SetConeOutsideVolume, xkrnl::CallConv::Stdcall>("IDirectSoundBuffer_SetConeOutsideVolume"),
        xkrnl::xdk_row<&IDirectSoundBuffer_SetMaxDistance, xkrnl::CallConv::Stdcall>("IDirectSoundBuffer_SetMaxDistance"),
        xkrnl::xdk_row<&IDirectSoundBuffer_SetMinDistance, xkrnl::CallConv::Stdcall>("IDirectSoundBuffer_SetMinDistance"),
        xkrnl::xdk_row<&IDirectSoundBuffer_SetMode, xkrnl::CallConv::Stdcall>("IDirectSoundBuffer_SetMode"),
        xkrnl::xdk_row<&IDirectSoundBuffer_SetPosition, xkrnl::CallConv::Stdcall>("IDirectSoundBuffer_SetPosition"),
        xkrnl::xdk_row<&IDirectSoundBuffer_SetVelocity, xkrnl::CallConv::Stdcall>("IDirectSoundBuffer_SetVelocity"),
        xkrnl::xdk_row<&IDirectSoundBuffer_SetDistanceFactor, xkrnl::CallConv::Stdcall>("IDirectSoundBuffer_SetDistanceFactor"),
        xkrnl::xdk_row<&IDirectSoundBuffer_SetDopplerFactor, xkrnl::CallConv::Stdcall>("IDirectSoundBuffer_SetDopplerFactor"),
        xkrnl::xdk_row<&IDirectSoundBuffer_SetRolloffFactor, xkrnl::CallConv::Stdcall>("IDirectSoundBuffer_SetRolloffFactor"),
        xkrnl::xdk_row<&IDirectSoundBuffer_SetI3DL2Source, xkrnl::CallConv::Stdcall>("IDirectSoundBuffer_SetI3DL2Source"),
    };
    return list;
}

}  // namespace xdsound
