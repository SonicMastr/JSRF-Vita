// What the mixer thread counts on the device: with --sound-timing the time of each frame's wait for the mixer's lock,
// voices, effects and output, the effects processor's instructions, the direct and reverb-only frames and the
// underruns, as one log line every period; and always, whether it keeps up. Plain C++ with the clock passed in, so that
// the PC tests check it (tests/audio/test_timing.cpp); sound_glue.cpp gives it the Vita's clock. Also the sound's
// run-time options.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "effects_path.h"

namespace jet2audio {

struct SoundOptions {
	bool timing = false;                      // --sound-timing 1: the report
	EffectsMode effects = EffectsMode::Auto;  // --sound-effects engine|direct|auto (effects_path.h)
};

// The environment's JET2_SOUND_TIMING and JET2_SOUND_EFFECTS (nullptr when unset), which host/platform_main.cpp sets
// from --sound-timing and --sound-effects.
SoundOptions ParseSoundOptions(const char * timingVariable, const char * effectsVariable);

// Whether the mixer makes the sound the output plays: a line each period in which it made less than 95% of it.
class PaceWatch {
public:
	PaceWatch(uint64_t periodMicros, unsigned framesPerSecond) : period_(periodMicros), framesPerSecond_(framesPerSecond) {}
	bool Frame(uint64_t now, char * line, size_t size);  // once for every frame made

private:
	uint64_t period_, begin_ = 0;
	unsigned framesPerSecond_, frames_ = 0;
	bool started_ = false;
};

class SoundTiming {
public:
	// Where a frame's speakers came from (effects_path.h).
	enum class Path { Engine, Direct, ReverbAlone, Dry };

	// A report every periodMicros; the output takes framesPerSecond frames.
	SoundTiming(uint64_t periodMicros, unsigned framesPerSecond);

	// Times in microseconds of one monotonic clock. A frame is FrameBegin, LockTaken, EffectsBegin, EffectsEnd,
	// FrameEnd.
	void FrameBegin(uint64_t now);
	void LockTaken(uint64_t now);
	void EffectsBegin(uint64_t now);
	void EffectsEnd(uint64_t now, uint64_t instructionsExecuted);  // the processor's running total
	void FrameEnd(uint64_t now, Path path);
	void Underrun() { underruns_++; }

	// When a period has passed since the last report (the first call starts it): writes the line and starts afresh.
	bool Report(uint64_t now, char * line, size_t size);

private:
	struct Parts {
		uint64_t wait = 0, voices = 0, effects = 0, output = 0;
		uint64_t Total() const { return wait + voices + effects + output; }
	};

	uint64_t period_;
	unsigned framesPerSecond_;
	uint64_t frameBegin_ = 0, lockTaken_ = 0, effectsBegin_ = 0, effectsEnd_ = 0;
	uint64_t periodBegin_ = 0;
	bool started_ = false;
	uint64_t executedAtReport_ = 0, executed_ = 0;
	unsigned frames_ = 0, direct_ = 0, alone_ = 0, dry_ = 0, underruns_ = 0;
	Parts sum_, worst_;
};

}  // namespace jet2audio
