// The mixer thread's counters and options (sound_timing.h).
#include "sound_timing.h"

#include <stdio.h>
#include <string.h>

namespace jet2audio {

SoundOptions ParseSoundOptions(const char * timingVariable, const char * effectsVariable) {
	SoundOptions result;
	if (timingVariable) result.timing = strcmp(timingVariable, "0") != 0;
	if (effectsVariable && !strcmp(effectsVariable, "engine")) result.effects = EffectsMode::Engine;
	if (effectsVariable && !strcmp(effectsVariable, "direct")) result.effects = EffectsMode::Direct;
	return result;
}

bool PaceWatch::Frame(uint64_t now, char * line, size_t size) {
	if (!started_) {
		started_ = true;
		begin_ = now;
	}
	frames_++;
	if (now - begin_ < period_) return false;
	unsigned percent = (unsigned)(100.0 * frames_ / ((double)(now - begin_) / 1e6 * framesPerSecond_) + 0.5);
	begin_ = now;
	frames_ = 0;
	if (percent >= 95) return false;
	snprintf(line, size, "sound: THE MIXER IS BEHIND: it made %u%% of the sound it owed in the last second", percent);
	return true;
}

SoundTiming::SoundTiming(uint64_t periodMicros, unsigned framesPerSecond)
	: period_(periodMicros), framesPerSecond_(framesPerSecond) {}

void SoundTiming::FrameBegin(uint64_t now) {
	frameBegin_ = now;
	lockTaken_ = effectsBegin_ = effectsEnd_ = now;
}

void SoundTiming::LockTaken(uint64_t now) {
	lockTaken_ = now;
}

void SoundTiming::EffectsBegin(uint64_t now) {
	effectsBegin_ = now;
}

void SoundTiming::EffectsEnd(uint64_t now, uint64_t instructionsExecuted) {
	effectsEnd_ = now;
	executed_ = instructionsExecuted;
}

void SoundTiming::FrameEnd(uint64_t now, Path path) {
	Parts frame;
	frame.wait = lockTaken_ - frameBegin_;
	frame.voices = effectsBegin_ - lockTaken_;
	frame.effects = effectsEnd_ - effectsBegin_;
	frame.output = now - effectsEnd_;
	sum_.wait += frame.wait;
	sum_.voices += frame.voices;
	sum_.effects += frame.effects;
	sum_.output += frame.output;
	if (frame.Total() > worst_.Total()) worst_ = frame;
	frames_++;
	direct_ += path == Path::Direct;
	alone_ += path == Path::ReverbAlone;
	dry_ += path == Path::Dry;
}

bool SoundTiming::Report(uint64_t now, char * line, size_t size) {
	if (!started_) {
		started_ = true;
		periodBegin_ = now;
		return false;
	}
	if (now - periodBegin_ < period_ || !frames_) return false;
	double seconds = (double)(now - periodBegin_) / 1e6;
	// 100% when the mixer keeps up with the output; less means it is starving the device
	unsigned percent = (unsigned)(100.0 * frames_ / (seconds * framesPerSecond_) + 0.5);
	snprintf(line, size,
		"sound timing: %u frames in %.1f s (%u%% of the output's rate); us a frame: lock wait %u voices %u effects %u "
		"output %u; worst frame %u us (lock wait %u voices %u effects %u output %u); %u DSP instructions a frame; "
		"%u direct frames; %u reverb-only frames; %u frames without effects; %u underruns",
		frames_, seconds, percent, (unsigned)(sum_.wait / frames_), (unsigned)(sum_.voices / frames_),
		(unsigned)(sum_.effects / frames_), (unsigned)(sum_.output / frames_), (unsigned)worst_.Total(),
		(unsigned)worst_.wait, (unsigned)worst_.voices, (unsigned)worst_.effects, (unsigned)worst_.output,
		(unsigned)((executed_ - executedAtReport_) / frames_), direct_, alone_, dry_, underruns_);
	periodBegin_ = now;
	executedAtReport_ = executed_;
	frames_ = direct_ = alone_ = dry_ = underruns_ = 0;
	sum_ = worst_ = Parts();
	return true;
}

}  // namespace jet2audio
