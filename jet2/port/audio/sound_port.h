// What the edited copy of Jet2's host/sound.cpp calls of the port (audio/sound_patches.py). Every call is made on the
// mixer thread.
#pragma once
#include <stdint.h>

namespace jet2audio {
namespace sound {

void StartMixerThread();  // the thread's floating point mode, and the run's sound options
bool EffectsEnabled();    // false with --sound-effects off
// The parts of one frame, for --sound-timing (sound_timing.h).
void FrameBegin();
void EffectsBegin();
void EffectsEnd(uint64_t instructionsExecuted);
void FrameEnd();
void Underrun();

}  // namespace sound
}  // namespace jet2audio
