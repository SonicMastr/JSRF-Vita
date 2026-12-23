// The effects image on Jet2's interpreter, set up as the game sets it up: downloaded from the user's disc, with the
// I3DL2 reverb's parameters computed by Jet2's own code. See extract_from_jet2.py for where the functions come from.
#pragma once
#include "jet2_reference.h"

// Internal to each test file that includes it: the extracted code defines its own globals.
namespace {
namespace reference {

#include <image_load.inc>  // written by extract_from_jet2.py into the build folder

// The game names effect 0 as the image's I3DL2 reverb (CTrtSoundXbox::effectsLocReverb, set to 0 by
// SoundBankPlay.cpp before it downloads the image).
constexpr DWORD GAME_REVERB_EFFECT = 0;

inline bool LoadImage(const std::vector<BYTE> & image) {
	if (!DownloadImage(image.data(), (DWORD)image.size())) return false;
	s_reverbIndex = GAME_REVERB_EFFECT;
	return true;
}

// The game commits a listener with these properties.
inline bool SetReverb(const I3dl2Listener & listener) {
	constexpr DWORD PARAMETER_BYTES = 0x118;   // of the effect's state, what comes before its delay lines
	const bool present = GetEffectData(s_reverbIndex, 0, &s_reverb, PARAMETER_BYTES);
	if (present) ApplyReverb(listener);
	return present;
}

}  // namespace reference
}  // namespace
