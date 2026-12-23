// What the mixer thread counts on the device when --sound-timing is on: the time of each frame's voices, effects and
// output, the effects processor's instructions and the device's underruns, written as one log line every period.
// Plain C++ with the clock passed in, so that the PC tests check it (tests/audio/test_timing.cpp); sound_glue.cpp
// gives it the Vita's clock. Also the sound's run-time options.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include <string>
#include <utility>
#include <vector>

namespace jet2audio {

struct SoundOptions {
	bool timing = false;  // --sound-timing 1: the report
	bool effects = true;  // --sound-effects off: the global processor is bypassed (a debugging aid: the sound is dry)
};

// jet2.cfg's options the platform did not take (jet2::Config::other), then the environment's JET2_SOUND_TIMING and
// JET2_SOUND_EFFECTS (nullptr when unset), which win.
SoundOptions ParseSoundOptions(const std::vector<std::pair<std::string, std::string>> & options,
	const char * timingVariable, const char * effectsVariable);

class SoundTiming {
public:
	// A report every periodMicros; the output takes framesPerSecond frames.
	SoundTiming(uint64_t periodMicros, unsigned framesPerSecond);

	// Times in microseconds of one monotonic clock. A frame is FrameBegin, EffectsBegin, EffectsEnd, FrameEnd.
	void FrameBegin(uint64_t now);
	void EffectsBegin(uint64_t now);
	void EffectsEnd(uint64_t now, uint64_t instructionsExecuted);  // the processor's running total
	void FrameEnd(uint64_t now);
	void Underrun() { underruns_++; }

	// When a period has passed since the last report (the first call starts it): writes the line and starts afresh.
	bool Report(uint64_t now, char * line, size_t size);

private:
	struct Parts {
		uint64_t voices = 0, effects = 0, output = 0;
		uint64_t Total() const { return voices + effects + output; }
	};

	uint64_t period_;
	unsigned framesPerSecond_;
	uint64_t frameBegin_ = 0, effectsBegin_ = 0, effectsEnd_ = 0;
	uint64_t periodBegin_ = 0;
	bool started_ = false;
	uint64_t executedAtReport_ = 0, executed_ = 0;
	unsigned frames_ = 0, underruns_ = 0;
	Parts sum_, worst_;
};

}  // namespace jet2audio
