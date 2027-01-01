// The effects program run for its I3DL2 reverb alone: effect 0, the reverb, on the engine; the nine stages that carry its
// output into the speaker bins natively; then the direct matrix (effects_path.h) for the rest of the program, which with
// the default parameters and nothing on the other effects' sends only passes the speaker bins on.
//
// What the reverb's output goes through, traced on the user's image (bins 6 to 9 are the reverb's outputs):
//   effect 1      the ears' crosstalk: four bins, delayed by 11 samples and filtered, into four buffers
//   effects 2-5   splitters: each buffer, with its gains, into the speaker bins and further buffers
//   effects 6-9   mixes of two buffers into a speaker bin or a buffer
//   effect 16     (the second reverb) zeroes those buffers for the next frame
// The stages' routing and gains are read from their states at run time, as the program reads them; the code of the image
// is checked only by its size. test_reverb_image.cpp holds all of it to the whole program bit for bit.
#pragma once
#include <stdint.h>

#include <vector>

#include "gp_engine.h"

namespace jet2audio {

struct EffectPlace {
	uint32_t codeAt = 0, codeWords = 0;  // in P memory
	uint32_t stateWord = 0;              // in X memory
};

struct ReverbChain {
	static constexpr int EFFECTS = 10;  // the reverb and the nine stages after it
	EffectPlace effects[EFFECTS];
};

// The image is laid out as the stages were written for, and reverbGainsWord is in effect 0's state.
bool ChainUsable(const ReverbChain & chain, uint32_t reverbGainsWord);
// The blocks of samples that the stages read and write, by the addresses in their states: each in one piece, and no two of
// them overlapping in part, as the stages' vectors need it. For once, when the program has set the stages up.
bool StagesInPlace(const GpEngine & gp, const ReverbChain & chain);
// The reverb and every stage have run once (the program's own first run sets them up), and the processor's scaling is
// off. When not, only the whole program's frame will do.
bool ProgramSettled(const GpEngine & gp, const ReverbChain & chain);
// The host has given the reverb parameters that it has not taken up yet.
bool ParametersWait(const GpEngine & gp, const ReverbChain & chain);

// Effect 0, natively when it is the known one and can be (reverb_effect.h), else on the engine, then the stages: the mix
// bins in X memory are left as the whole program leaves bins 0 to 5. The reverb's delay lines are noted in `lines`. False
// when the engine stops.
bool RunReverbAlone(GpEngine & gp, const ReverbChain & chain, bool known, uint64_t budget,
	std::vector<ScratchLine> & lines);

// The crosstalk stage's delay rings and filters hold no more than one step (truncation can leave -1 in them for good).
bool StagesQuiet(const GpEngine & gp, const ReverbChain & chain);
// Every word of the delay lines is within one step of 0. With truncating arithmetic the reverb's feedback never comes to
// 0: it ends in a cycle of 0 and -1. False when there are no lines yet.
bool LinesQuiet(const GpEngine & gp, const std::vector<ScratchLine> & lines);

}  // namespace jet2audio
