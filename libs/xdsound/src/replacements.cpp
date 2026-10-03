// The DirectSound functions xdsound replaces, named as in symbols/xdk.csv. All 50 are stdcall (plan Task 1, notes §1).
// The three redirect=no stubs (IDirectSoundBuffer_Unlock, dsound__FUN_0019E4BC, dsound__FUN_0019E4C1: XOR EAX,EAX; RET n)
// are not registered: they run natively.
#include "xdsound/xdsound.h"

namespace xdsound {
namespace {

template <typename F>
xkrnl::XdkReplacement stdcall_row(const char* name, F* function) {
    return xkrnl::XdkReplacement{name, reinterpret_cast<const void*>(function), xkrnl::CallConv::Stdcall};
}

}  // namespace

const std::vector<xkrnl::XdkReplacement>& replacements() {
    static const std::vector<xkrnl::XdkReplacement> list = {
        // The DirectSound object (dsound.cpp)
        stdcall_row("DirectSoundCreate", &DirectSoundCreate),
        stdcall_row("IDirectSound_AddRef", &IDirectSound_AddRef),
        stdcall_row("IDirectSound_Release", &IDirectSound_Release),
        stdcall_row("IDirectSound_GetCaps", &IDirectSound_GetCaps),
        stdcall_row("IDirectSound_GetSpeakerConfig", &IDirectSound_GetSpeakerConfig),
        stdcall_row("IDirectSound_DownloadEffectsImage", &IDirectSound_DownloadEffectsImage),
        stdcall_row("IDirectSound_GetEffectData", &IDirectSound_GetEffectData),
        stdcall_row("IDirectSound_SetEffectData", &IDirectSound_SetEffectData),
        stdcall_row("IDirectSound_CommitDeferredSettings", &IDirectSound_CommitDeferredSettings),
        stdcall_row("IDirectSound_CreateSoundBuffer", &IDirectSound_CreateSoundBuffer),
        stdcall_row("IDirectSound_SetAllParameters", &IDirectSound_SetAllParameters),
        stdcall_row("IDirectSound_SetDistanceFactor", &IDirectSound_SetDistanceFactor),
        stdcall_row("IDirectSound_SetDopplerFactor", &IDirectSound_SetDopplerFactor),
        stdcall_row("IDirectSound_SetOrientation", &IDirectSound_SetOrientation),
        stdcall_row("IDirectSound_SetPosition", &IDirectSound_SetPosition),
        stdcall_row("IDirectSound_SetRolloffFactor", &IDirectSound_SetRolloffFactor),
        stdcall_row("IDirectSound_SetVelocity", &IDirectSound_SetVelocity),
        stdcall_row("IDirectSound_SetI3DL2Listener", &IDirectSound_SetI3DL2Listener),
        stdcall_row("DirectSoundDoWork", &DirectSoundDoWork),
        stdcall_row("dsound__FUN_0019E523", &dsound__FUN_0019E523),
        // Buffers (buffer_api.cpp)
        stdcall_row("IDirectSoundBuffer_AddRef", &IDirectSoundBuffer_AddRef),
        stdcall_row("IDirectSoundBuffer_Release", &IDirectSoundBuffer_Release),
        stdcall_row("IDirectSoundBuffer_SetVolume", &IDirectSoundBuffer_SetVolume),
        stdcall_row("IDirectSoundBuffer_SetLFO", &IDirectSoundBuffer_SetLFO),
        stdcall_row("IDirectSoundBuffer_SetEG", &IDirectSoundBuffer_SetEG),
        stdcall_row("IDirectSoundBuffer_SetFilter", &IDirectSoundBuffer_SetFilter),
        stdcall_row("IDirectSoundBuffer_SetHeadroom", &IDirectSoundBuffer_SetHeadroom),
        stdcall_row("IDirectSoundBuffer_SetMixBins", &IDirectSoundBuffer_SetMixBins),
        stdcall_row("IDirectSoundBuffer_Play", &IDirectSoundBuffer_Play),
        stdcall_row("IDirectSoundBuffer_Stop", &IDirectSoundBuffer_Stop),
        stdcall_row("IDirectSoundBuffer_SetLoopRegion", &IDirectSoundBuffer_SetLoopRegion),
        stdcall_row("IDirectSoundBuffer_GetStatus", &IDirectSoundBuffer_GetStatus),
        stdcall_row("IDirectSoundBuffer_GetCurrentPosition", &IDirectSoundBuffer_GetCurrentPosition),
        stdcall_row("IDirectSoundBuffer_SetCurrentPosition", &IDirectSoundBuffer_SetCurrentPosition),
        stdcall_row("IDirectSoundBuffer_Lock", &IDirectSoundBuffer_Lock),
        stdcall_row("IDirectSoundBuffer_SetFrequency", &IDirectSoundBuffer_SetFrequency),
        stdcall_row("IDirectSoundBuffer_SetBufferData", &IDirectSoundBuffer_SetBufferData),
        stdcall_row("IDirectSoundBuffer_SetAllParameters", &IDirectSoundBuffer_SetAllParameters),
        stdcall_row("IDirectSoundBuffer_SetConeAngles", &IDirectSoundBuffer_SetConeAngles),
        stdcall_row("IDirectSoundBuffer_SetConeOrientation", &IDirectSoundBuffer_SetConeOrientation),
        stdcall_row("IDirectSoundBuffer_SetConeOutsideVolume", &IDirectSoundBuffer_SetConeOutsideVolume),
        stdcall_row("IDirectSoundBuffer_SetMaxDistance", &IDirectSoundBuffer_SetMaxDistance),
        stdcall_row("IDirectSoundBuffer_SetMinDistance", &IDirectSoundBuffer_SetMinDistance),
        stdcall_row("IDirectSoundBuffer_SetMode", &IDirectSoundBuffer_SetMode),
        stdcall_row("IDirectSoundBuffer_SetPosition", &IDirectSoundBuffer_SetPosition),
        stdcall_row("IDirectSoundBuffer_SetVelocity", &IDirectSoundBuffer_SetVelocity),
        stdcall_row("IDirectSoundBuffer_SetDistanceFactor", &IDirectSoundBuffer_SetDistanceFactor),
        stdcall_row("IDirectSoundBuffer_SetDopplerFactor", &IDirectSoundBuffer_SetDopplerFactor),
        stdcall_row("IDirectSoundBuffer_SetRolloffFactor", &IDirectSoundBuffer_SetRolloffFactor),
        stdcall_row("IDirectSoundBuffer_SetI3DL2Source", &IDirectSoundBuffer_SetI3DL2Source),
    };
    return list;
}

}  // namespace xdsound
