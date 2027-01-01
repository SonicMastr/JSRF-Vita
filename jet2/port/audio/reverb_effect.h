// Effect 0 of the game's effects image, the I3DL2 reverb, as native code in place of its DSP56300 instructions.
//
// On the engine (gp_engine.h) a frame of it takes about 0.48 ms of the 0.67 ms that 32 samples last, so the mixer's core
// was all but full in the sewer stages. The effect is a fixed sequence of some sixty simple operations on blocks of
// 16 samples (the reverb runs at half the rate), and as vectors they take a small part of that.
//
// The sequence was traced on the user's image, and only that code is replaced: ReverbEffectKnown compares a hash of it and
// the layout of its state; any other image stays with the engine. test_reverb_effect.cpp holds the results to the engine
// bit for bit.
//
// The listener's parameters change from one part of the sewers to the next, and the reverb moves to them over some 330
// frames. The program does that in two subroutines of its own, which work on the state alone and take few instructions
// (340 once, then 150 a frame of its 6400). Those run on the engine, between the native parts of the frame.
#pragma once
#include <stdint.h>

#include "gp_engine.h"

namespace jet2audio {

// The effect whose code is `codeWords` words at `codeAt` in P memory, with its state at `state` in X memory, is the one
// this file was written for. For once after an image was loaded and has run: it looks at all of the code.
bool ReverbEffectKnown(const GpEngine & gp, uint32_t codeAt, uint32_t codeWords, uint32_t state);

// A known effect's next frame is one that RunReverbEffect can do: the effect has run before (its first frame sets it up),
// and the form of its outputs and the processor's arithmetic are those this file was written for.
bool ReverbEffectRuns(const GpEngine & gp, uint32_t state);

// One frame of a known effect: the reverb's send bin into its output bins, with new parameters taken up when the host has
// given some. Everything that outlasts the frame is as the program leaves it: the filters, the lists, the delay lines in
// the scratch memory. The blocks that the next frame's first list fills again are not, nor is the send bin. False when the
// engine stopped in one of the program's subroutines.
bool RunReverbEffect(GpEngine & gp, uint32_t codeAt, uint32_t state);

}  // namespace jet2audio
