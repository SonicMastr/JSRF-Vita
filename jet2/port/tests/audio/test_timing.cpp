// The device counters of the mixer thread (sound_timing.h): hand-worked times, and the options that turn them on.
#include <string>
#include <utility>
#include <vector>

#include <doctest.h>

#include "sound_timing.h"

using jet2audio::SoundOptions;
using jet2audio::SoundTiming;

namespace {

// One frame starting at `at`: voices, effects and output take the given microseconds.
void Frame(SoundTiming & timing, uint64_t at, uint64_t voices, uint64_t effects, uint64_t output, uint64_t executed) {
	timing.FrameBegin(at);
	timing.EffectsBegin(at + voices);
	timing.EffectsEnd(at + voices + effects, executed);
	timing.FrameEnd(at + voices + effects + output);
}

}  // namespace

TEST_CASE("the report gives the average and the worst frame, split by part") {
	SoundTiming timing(1000000, 1500);  // a report a second, 1500 frames a second of sound
	char line[512];
	CHECK_FALSE(timing.Report(0, line, sizeof line));
	Frame(timing, 0, 10, 300, 20, 1000);       // total 330
	Frame(timing, 1000, 30, 500, 40, 3000);    // total 570, the worst
	CHECK_FALSE(timing.Report(999999, line, sizeof line));
	timing.Underrun();
	timing.Underrun();
	REQUIRE(timing.Report(1000000, line, sizeof line));
	CHECK(std::string(line) ==
		"sound timing: 2 frames in 1.0 s (0% of the output's rate); us a frame: voices 20 effects 400 output 30; "
		"worst frame 570 us (voices 30 effects 500 output 40); 1500 DSP instructions a frame; 2 underruns");
}

TEST_CASE("a report starts the next period afresh, the instruction count staying cumulative") {
	SoundTiming timing(1000000, 1500);
	char line[512];
	timing.Report(0, line, sizeof line);
	Frame(timing, 0, 100, 100, 100, 5000);
	REQUIRE(timing.Report(1000000, line, sizeof line));
	for (int i = 0; i < 1500; i++) Frame(timing, 1000000 + i * 600, 1, 2, 3, 5000 + (i + 1) * 28000ull);
	REQUIRE(timing.Report(2000000, line, sizeof line));
	CHECK(std::string(line) ==
		"sound timing: 1500 frames in 1.0 s (100% of the output's rate); us a frame: voices 1 effects 2 output 3; "
		"worst frame 6 us (voices 1 effects 2 output 3); 28000 DSP instructions a frame; 0 underruns");
}

TEST_CASE("a period with no frames gives no report") {
	SoundTiming timing(1000000, 1500);
	char line[512];
	timing.Report(0, line, sizeof line);
	CHECK_FALSE(timing.Report(5000000, line, sizeof line));
}

TEST_CASE("sound options come from jet2.cfg's lines, the environment winning") {
	using Options = std::vector<std::pair<std::string, std::string>>;
	SoundOptions none = jet2audio::ParseSoundOptions({}, nullptr, nullptr);
	CHECK_FALSE(none.timing);
	CHECK(none.effects);

	Options file = { { "--renderer", "gxm" }, { "--sound-timing", "1" }, { "--sound-effects", "off" } };
	SoundOptions given = jet2audio::ParseSoundOptions(file, nullptr, nullptr);
	CHECK(given.timing);
	CHECK_FALSE(given.effects);

	SoundOptions overridden = jet2audio::ParseSoundOptions(file, "0", "on");
	CHECK_FALSE(overridden.timing);
	CHECK(overridden.effects);
}
