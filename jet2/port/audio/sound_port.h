// What the edited copy of Jet2's host/sound.cpp calls of the port (audio/sound_patches.py). Every call is made on the
// mixer thread.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace jet2audio {

class GpEngine;
namespace sound {

void StartMixerThread();  // the thread's floating point mode, and the run's sound options
void YieldToLockWaiter();  // while a thread waits for the mixer's lock
// Between two voices, the lock just left: gives a thread that `waiting` counts the time to wake and take it.
void LetLockWaiterIn(const volatile int * waiting);   // the LONG of platform/include/windows.h

// The effects (effects_path.h). ImageLoaded and Direct are called with the processor's lock held.
void ImageLoaded();                  // a new effects image
void EffectDataWritten();            // the game's SetEffectData; on the game's thread
bool Direct(const float * bins, float * speakers, GpEngine & gp, uint32_t reverbGainsWord, size_t delayLines, int room,
	uint32_t written = 0xFFFFFFFF, bool inRegisters = false);   // the last two: effects_path.h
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
