// What the edited copy of Jet2's host/sound.cpp calls of the port (audio/sound_patches.py). Every call is made on the
// mixer thread.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "reverb_stages.h"

struct SDL_AudioStream;

namespace jet2audio {

class GpEngine;
namespace sound {

void StartMixerThread();  // the thread's floating point mode, and the run's sound options
void PlaceOutputThread(SDL_AudioStream * stream);  // before the stream's device runs: SDL's thread for it gets its place
void YieldToLockWaiter();  // while a thread waits for the mixer's lock
// Between two voices, the lock just left: gives a thread that `waiting` counts the time to wake and take it.
void LetLockWaiterIn(const volatile int * waiting);   // the LONG of platform/include/windows.h

// The effects (effects_path.h). ImageLoaded and Shortcut are called with the processor's lock held.
void ImageLoaded(const ReverbChain & chain);  // a new effects image, and where its first ten effects are
void EffectDataWritten();            // the game's SetEffectData; on the game's thread
void Queued(int blocks);             // before a block is mixed: the blocks queued and not yet played
// The frame's speakers without the whole effects program, or false: run it, then call EngineRan.
bool Shortcut(const float * bins, float * speakers, GpEngine & gp, uint32_t reverbGainsWord, size_t delayLines, int room,
	uint32_t written = 0xFFFFFFFF);   // written: effects_path.h
void EngineRan(const float * bins, const float * speakers);

// The parts of one frame, for --sound-timing (sound_timing.h).
void FrameBegin();
void LockTaken();
void EffectsBegin();
void EffectsEnd(uint64_t instructionsExecuted);
void FrameEnd();
void Underrun();
void ResamplerTableBuilt(double step, int taps);  // the mixer makes a resampler's table: a long frame

}  // namespace sound
}  // namespace jet2audio
