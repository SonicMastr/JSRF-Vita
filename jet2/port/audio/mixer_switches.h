// The speed switches of the mixer's faster ways (profile/ab_switch.h), which audio/mixer_patches.py puts into Jet2's
// host/sound.cpp and host/spatial.cpp. Every one of them may turn between any two mix blocks: both ways of each keep
// the same state (tests/audio/link/test_mixer_compare.cpp turns them while it mixes).
#pragma once
#include "../profile/ab_switch.h"

namespace jet2audio {
namespace m33 {

// A voice's 32 samples at once: its positions in fixed point, its source frames in runs, its kernel in vectors
// (sinc_frame.h), and the decoded ADPCM block's bytes compared in words (voice_cache.h).
inline jet2::ab::Switch voice("JET2_M33_MIX_VOICE");

// Only the buffers that can need it are looked at for a mix block, not all the game's buffers (awake_voices.h).
inline jet2::ab::Switch walk("JET2_M33_MIX_WALK");

// The direct path looks only at the bins that a voice wrote and rounds them in vector registers (effects_path.h).
inline jet2::ab::Switch direct("JET2_M33_MIX_DIRECT");

// The loops after a voice's samples are made, in vector registers (gain_ramp.h).
inline jet2::ab::Switch bus("JET2_M33_MIX_BUS");

}  // namespace m33
}  // namespace jet2audio
