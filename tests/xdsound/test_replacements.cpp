// The xdsound registration table: each row's name, function and convention, exactly (the pattern of
// tests/xd3d8/test_replacements.cpp). A swapped name/function pair would corrupt the guest's stack.
#include <doctest/doctest.h>
#include <xdsound/xdsound.h>

#include <map>
#include <string>

namespace {

struct Expected {
    const void* function;
    xkrnl::CallConv conv;
};

template <typename F>
Expected stdcall_row(F* f) {
    return Expected{reinterpret_cast<const void*>(f), xkrnl::CallConv::Stdcall};
}

}  // namespace

TEST_CASE("xdsound::replacements lists every replacement with its exact function and convention") {
    using namespace xdsound;
    // Notes section 1, DSOUND table: 53 rows, minus the three redirect=no stubs (IDirectSoundBuffer_Unlock and
    // the two XOR EAX,EAX functions, which run natively). All 50 are stdcall.
    const std::map<std::string, Expected> expected = {
        {"DirectSoundCreate", stdcall_row(&DirectSoundCreate)},
        {"IDirectSound_AddRef", stdcall_row(&IDirectSound_AddRef)},
        {"IDirectSound_Release", stdcall_row(&IDirectSound_Release)},
        {"IDirectSound_GetCaps", stdcall_row(&IDirectSound_GetCaps)},
        {"IDirectSound_GetSpeakerConfig", stdcall_row(&IDirectSound_GetSpeakerConfig)},
        {"IDirectSound_DownloadEffectsImage", stdcall_row(&IDirectSound_DownloadEffectsImage)},
        {"IDirectSound_GetEffectData", stdcall_row(&IDirectSound_GetEffectData)},
        {"IDirectSound_SetEffectData", stdcall_row(&IDirectSound_SetEffectData)},
        {"IDirectSound_CommitDeferredSettings", stdcall_row(&IDirectSound_CommitDeferredSettings)},
        {"IDirectSound_CreateSoundBuffer", stdcall_row(&IDirectSound_CreateSoundBuffer)},
        {"IDirectSound_SetAllParameters", stdcall_row(&IDirectSound_SetAllParameters)},
        {"IDirectSound_SetDistanceFactor", stdcall_row(&IDirectSound_SetDistanceFactor)},
        {"IDirectSound_SetDopplerFactor", stdcall_row(&IDirectSound_SetDopplerFactor)},
        {"IDirectSound_SetOrientation", stdcall_row(&IDirectSound_SetOrientation)},
        {"IDirectSound_SetPosition", stdcall_row(&IDirectSound_SetPosition)},
        {"IDirectSound_SetRolloffFactor", stdcall_row(&IDirectSound_SetRolloffFactor)},
        {"IDirectSound_SetVelocity", stdcall_row(&IDirectSound_SetVelocity)},
        {"IDirectSound_SetI3DL2Listener", stdcall_row(&IDirectSound_SetI3DL2Listener)},
        {"DirectSoundDoWork", stdcall_row(&DirectSoundDoWork)},
        {"dsound__FUN_0019E523", stdcall_row(&dsound__FUN_0019E523)},
        {"IDirectSoundBuffer_AddRef", stdcall_row(&IDirectSoundBuffer_AddRef)},
        {"IDirectSoundBuffer_Release", stdcall_row(&IDirectSoundBuffer_Release)},
        {"IDirectSoundBuffer_SetVolume", stdcall_row(&IDirectSoundBuffer_SetVolume)},
        {"IDirectSoundBuffer_SetLFO", stdcall_row(&IDirectSoundBuffer_SetLFO)},
        {"IDirectSoundBuffer_SetEG", stdcall_row(&IDirectSoundBuffer_SetEG)},
        {"IDirectSoundBuffer_SetFilter", stdcall_row(&IDirectSoundBuffer_SetFilter)},
        {"IDirectSoundBuffer_SetHeadroom", stdcall_row(&IDirectSoundBuffer_SetHeadroom)},
        {"IDirectSoundBuffer_SetMixBins", stdcall_row(&IDirectSoundBuffer_SetMixBins)},
        {"IDirectSoundBuffer_Play", stdcall_row(&IDirectSoundBuffer_Play)},
        {"IDirectSoundBuffer_Stop", stdcall_row(&IDirectSoundBuffer_Stop)},
        {"IDirectSoundBuffer_SetLoopRegion", stdcall_row(&IDirectSoundBuffer_SetLoopRegion)},
        {"IDirectSoundBuffer_GetStatus", stdcall_row(&IDirectSoundBuffer_GetStatus)},
        {"IDirectSoundBuffer_GetCurrentPosition", stdcall_row(&IDirectSoundBuffer_GetCurrentPosition)},
        {"IDirectSoundBuffer_SetCurrentPosition", stdcall_row(&IDirectSoundBuffer_SetCurrentPosition)},
        {"IDirectSoundBuffer_Lock", stdcall_row(&IDirectSoundBuffer_Lock)},
        {"IDirectSoundBuffer_SetFrequency", stdcall_row(&IDirectSoundBuffer_SetFrequency)},
        {"IDirectSoundBuffer_SetBufferData", stdcall_row(&IDirectSoundBuffer_SetBufferData)},
        {"IDirectSoundBuffer_SetAllParameters", stdcall_row(&IDirectSoundBuffer_SetAllParameters)},
        {"IDirectSoundBuffer_SetConeAngles", stdcall_row(&IDirectSoundBuffer_SetConeAngles)},
        {"IDirectSoundBuffer_SetConeOrientation", stdcall_row(&IDirectSoundBuffer_SetConeOrientation)},
        {"IDirectSoundBuffer_SetConeOutsideVolume", stdcall_row(&IDirectSoundBuffer_SetConeOutsideVolume)},
        {"IDirectSoundBuffer_SetMaxDistance", stdcall_row(&IDirectSoundBuffer_SetMaxDistance)},
        {"IDirectSoundBuffer_SetMinDistance", stdcall_row(&IDirectSoundBuffer_SetMinDistance)},
        {"IDirectSoundBuffer_SetMode", stdcall_row(&IDirectSoundBuffer_SetMode)},
        {"IDirectSoundBuffer_SetPosition", stdcall_row(&IDirectSoundBuffer_SetPosition)},
        {"IDirectSoundBuffer_SetVelocity", stdcall_row(&IDirectSoundBuffer_SetVelocity)},
        {"IDirectSoundBuffer_SetDistanceFactor", stdcall_row(&IDirectSoundBuffer_SetDistanceFactor)},
        {"IDirectSoundBuffer_SetDopplerFactor", stdcall_row(&IDirectSoundBuffer_SetDopplerFactor)},
        {"IDirectSoundBuffer_SetRolloffFactor", stdcall_row(&IDirectSoundBuffer_SetRolloffFactor)},
        {"IDirectSoundBuffer_SetI3DL2Source", stdcall_row(&IDirectSoundBuffer_SetI3DL2Source)},
    };
    const auto& table = replacements();
    CHECK(table.size() == 50);
    CHECK(table.size() == expected.size());
    for (const xkrnl::XdkReplacement& row : table) {
        INFO(row.name);
        const auto it = expected.find(row.name);
        REQUIRE(it != expected.end());
        CHECK(row.function == it->second.function);
        CHECK(row.conv == it->second.conv);
    }
}
