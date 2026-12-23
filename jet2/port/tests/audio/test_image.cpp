// The user's effects image on the interpreter and on the engine, thousands of frames: after every frame every
// register, every word of X and Y memory and the instruction count must be the same, and the whole scratch memory and P
// memory every few frames. JSRF_DISC names the user's disc; JSRF_AUDIO_FRAMES the frames per case (default 3000).
#include <doctest.h>

#include "compare.h"
#include "image_run.h"

using jet2audio::GpEngine;
using namespace audio_test;

namespace {

int Frames() {
	const char * v = getenv("JSRF_AUDIO_FRAMES");
	return v && atoi(v) > 0 ? atoi(v) : 3000;
}

void Run(bool kernels) {
	std::vector<uint8_t> image = ReadImage();
	if (image.empty()) {
		MESSAGE("SKIPPED: set JSRF_DISC to the extracted disc to compare on the real effects image");
		return;
	}
	REQUIRE(reference::LoadImage(image));
	Dsp56300 & reference = *reference::s_gp;
	REQUIRE(reference::SetReverb(reference::s_listenerI3dl2));

	static GpEngine engine;
	engine.useKernels = kernels;
	CopyProcessor(reference, engine);
	engine.kernelSkipped = 0;

	Input input;
	std::vector<uint32_t> bins(BINS * BIN_SAMPLES);
	const int frames = Frames();
	uint64_t start = reference.executed;
	for (int frame = 0; frame < frames; frame++) {
		if (frame && frame % 401 == 0) HostWrites(reference, engine, [&] { REQUIRE(reference::SetReverb(Preset(frame / 401))); });
		HostWrites(reference, engine, reference::ServiceStateLoad);
		input.Fill((uint32_t)frame, bins.data());
		for (uint32_t i = 0; i < BINS * BIN_SAMPLES; i++) reference.x[MIX_BINS + i] = engine.x[MIX_BINS + i] = bins[i];
		reference.interrupts &= ~0x80u;
		engine.interrupts &= ~0x80u;
		bool a = reference.Call(PROCESS_ENTRY, FRAME_BUDGET);
		bool b = engine.Call(PROCESS_ENTRY, FRAME_BUDGET);
		REQUIRE(a);
		REQUIRE(b);
		std::string difference = Compare(reference, engine, true, frame % 64 == 0 || frame + 1 == frames);
		if (!difference.empty()) FAIL("frame " << frame << ": " << difference);
	}
	MESSAGE("frames " << frames << ", instructions a frame " << (reference.executed - start) / frames << ", of which in kernels "
		<< engine.kernelSkipped / frames);
}

}  // namespace

TEST_CASE("the effects image runs bit for bit, instruction by instruction") { Run(false); }

TEST_CASE("the effects image runs bit for bit with the native loops") { Run(true); }
