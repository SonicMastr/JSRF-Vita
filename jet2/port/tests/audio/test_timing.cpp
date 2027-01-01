// The device counters of the mixer thread (sound_timing.h): hand-worked times, and the options that turn them on.
#include <string>

#include <doctest.h>

#include "sound_timing.h"

using jet2audio::SoundOptions;
using jet2audio::SoundTiming;
using Path = jet2audio::SoundTiming::Path;

namespace {

// One frame starting at `at`: the wait for the mixer's lock, voices, effects and output take the given microseconds.
void Frame(SoundTiming & timing, uint64_t at, uint64_t wait, uint64_t voices, uint64_t effects, uint64_t output,
	uint64_t executed, Path path = Path::Engine) {
	timing.FrameBegin(at);
	timing.LockTaken(at + wait);
	timing.EffectsBegin(at + wait + voices);
	timing.EffectsEnd(at + wait + voices + effects, executed);
	timing.FrameEnd(at + wait + voices + effects + output, path);
}

}  // namespace

TEST_CASE("the report gives the average and the worst frame, split by part") {
	SoundTiming timing(1000000, 1500);  // a report a second, 1500 frames a second of sound
	char line[512];
	CHECK_FALSE(timing.Report(0, line, sizeof line));
	Frame(timing, 0, 2, 10, 300, 20, 1000, Path::Direct);    // total 332
	Frame(timing, 1000, 8, 30, 500, 40, 3000, Path::Dry);    // total 578, the worst
	CHECK_FALSE(timing.Report(999999, line, sizeof line));
	timing.Underrun();
	timing.Underrun();
	REQUIRE(timing.Report(1000000, line, sizeof line));
	CHECK(std::string(line) ==
		"sound timing: 2 frames in 1.0 s (0% of the output's rate); us a frame: lock wait 5 voices 20 effects 400 output 30; "
		"worst frame 578 us (lock wait 8 voices 30 effects 500 output 40); 1500 DSP instructions a frame; "
		"1 direct frames; 0 reverb-only frames; 1 frames without effects; 2 underruns");
}

TEST_CASE("a report starts the next period afresh, the instruction count staying cumulative") {
	SoundTiming timing(1000000, 1500);
	char line[512];
	timing.Report(0, line, sizeof line);
	Frame(timing, 0, 0, 100, 100, 100, 5000);
	REQUIRE(timing.Report(1000000, line, sizeof line));
	for (int i = 0; i < 1500; i++) Frame(timing, 1000000 + i * 600, 0, 1, 2, 3, 5000 + (i + 1) * 28000ull, i < 1000 ? Path::Direct : Path::ReverbAlone);
	REQUIRE(timing.Report(2000000, line, sizeof line));
	CHECK(std::string(line) ==
		"sound timing: 1500 frames in 1.0 s (100% of the output's rate); us a frame: lock wait 0 voices 1 effects 2 output 3; "
		"worst frame 6 us (lock wait 0 voices 1 effects 2 output 3); 28000 DSP instructions a frame; "
		"1000 direct frames; 500 reverb-only frames; 0 frames without effects; 0 underruns");
}

TEST_CASE("a period with no frames gives no report") {
	SoundTiming timing(1000000, 1500);
	char line[512];
	timing.Report(0, line, sizeof line);
	CHECK_FALSE(timing.Report(5000000, line, sizeof line));
}

TEST_CASE("the mixer says each second that it is behind, and nothing while it keeps up") {
	jet2audio::PaceWatch watch(1000000, 1500);
	char line[256];
	uint64_t now = 5000000;
	// keeping up: 1500 frames in each second
	for (int i = 0; i < 3000; i++, now += 666) CHECK_FALSE(watch.Frame(now, line, sizeof line));
	// each frame 1587 us, as measured with the engine on the Vita: 630 a second
	int lines = 0;
	for (int i = 0; i < 2000; i++, now += 1587)
		if (watch.Frame(now, line, sizeof line)) lines++;
	CHECK(lines == 3);
	CHECK(std::string(line) == "sound: THE MIXER IS BEHIND: it made 42% of the sound it owed in the last second");
}

TEST_CASE("sound options come from the environment the platform sets from jet2.cfg and the command line") {
	using jet2audio::EffectsMode;
	SoundOptions none = jet2audio::ParseSoundOptions(nullptr, nullptr);
	CHECK_FALSE(none.timing);
	CHECK(none.effects == EffectsMode::Auto);
	CHECK(jet2audio::ParseSoundOptions("1", "engine").timing);
	CHECK(jet2audio::ParseSoundOptions("1", "engine").effects == EffectsMode::Engine);
	CHECK(jet2audio::ParseSoundOptions("0", "direct").effects == EffectsMode::Direct);
	CHECK_FALSE(jet2audio::ParseSoundOptions("0", "direct").timing);
	CHECK(jet2audio::ParseSoundOptions(nullptr, "auto").effects == EffectsMode::Auto);
	CHECK(jet2audio::ParseSoundOptions(nullptr, "nonsense").effects == EffectsMode::Auto);
}
