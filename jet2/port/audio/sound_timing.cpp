// The mixer thread's counters and options (sound_timing.h).
#include "sound_timing.h"

#include <stdio.h>
#include <string.h>

namespace jet2audio {

SoundOptions ParseSoundOptions(const std::vector<std::pair<std::string, std::string>> & options,
	const char * timingVariable, const char * effectsVariable) {
	SoundOptions result;
	auto timing = [&result](const std::string & value) { result.timing = value != "0"; };
	auto effects = [&result](const std::string & value) { result.effects = value != "off" && value != "0"; };
	for (const auto & [name, value] : options) {
		if (name == "--sound-timing") timing(value);
		else if (name == "--sound-effects") effects(value);
	}
	if (timingVariable) timing(timingVariable);
	if (effectsVariable) effects(effectsVariable);
	return result;
}

SoundTiming::SoundTiming(uint64_t periodMicros, unsigned framesPerSecond)
	: period_(periodMicros), framesPerSecond_(framesPerSecond) {}

void SoundTiming::FrameBegin(uint64_t now) {
	frameBegin_ = now;
	effectsBegin_ = effectsEnd_ = now;
}

void SoundTiming::EffectsBegin(uint64_t now) {
	effectsBegin_ = now;
}

void SoundTiming::EffectsEnd(uint64_t now, uint64_t instructionsExecuted) {
	effectsEnd_ = now;
	executed_ = instructionsExecuted;
}

void SoundTiming::FrameEnd(uint64_t now) {
	Parts frame;
	frame.voices = effectsBegin_ - frameBegin_;
	frame.effects = effectsEnd_ - effectsBegin_;
	frame.output = now - effectsEnd_;
	sum_.voices += frame.voices;
	sum_.effects += frame.effects;
	sum_.output += frame.output;
	if (frame.Total() > worst_.Total()) worst_ = frame;
	frames_++;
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
		"sound timing: %u frames in %.1f s (%u%% of the output's rate); us a frame: voices %u effects %u output %u; "
		"worst frame %u us (voices %u effects %u output %u); %u DSP instructions a frame; %u underruns",
		frames_, seconds, percent, (unsigned)(sum_.voices / frames_), (unsigned)(sum_.effects / frames_),
		(unsigned)(sum_.output / frames_), (unsigned)worst_.Total(), (unsigned)worst_.voices,
		(unsigned)worst_.effects, (unsigned)worst_.output, (unsigned)((executed_ - executedAtReport_) / frames_),
		underruns_);
	periodBegin_ = now;
	executedAtReport_ = executed_;
	frames_ = underruns_ = 0;
	sum_ = worst_ = Parts();
	return true;
}

}  // namespace jet2audio
