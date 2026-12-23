// The time one frame of the effects program takes: Jet2's interpreter against the engine, without and with its native
// loops, on the same synthetic input. JSRF_DISC names the user's disc; argument 1 the frames (default 3000); argument
// 2 "interpreter", "plain" or "engine" to run only that one (for a profiler).
#include <stdarg.h>

#include <chrono>

#include "compare.h"
#include "image_run.h"

void HostLog(const char * format, ...) {
	va_list args;
	va_start(args, format);
	vfprintf(stderr, format, args);
	va_end(args);
	fputc('\n', stderr);
}

namespace jet2audio {
void GpLogLine(const char * line) { fprintf(stderr, "%s\n", line); }
}  // namespace jet2audio

using namespace audio_test;

namespace {

void Report(const Dsp56300 &, int) {}
void Report(jet2audio::GpEngine & engine, int frames) {
	printf("%30s%llu instructions/frame in native loops, %llu DMA words/frame\n", "",
		(unsigned long long)(engine.kernelSkipped / frames), (unsigned long long)(engine.dmaWords / frames));
	engine.kernelSkipped = engine.dmaWords = 0;
}

// Runs `frames` frames on a processor: inputs are prepared before the clock starts.
template <class Processor>
void Time(const char * name, Processor & gp, uint32_t * x, const std::vector<uint32_t> & inputs, int frames) {
	uint64_t before = gp.executed;
	auto t0 = std::chrono::steady_clock::now();
	for (int frame = 0; frame < frames; frame++) {
		memcpy(x + MIX_BINS, &inputs[(size_t)(frame % 256) * BINS * BIN_SAMPLES], BINS * BIN_SAMPLES * 4);
		gp.interrupts &= ~0x80u;
		if (!gp.Call(PROCESS_ENTRY, FRAME_BUDGET)) {
			printf("%s: call failed\n", name);
			exit(1);
		}
	}
	auto t1 = std::chrono::steady_clock::now();
	double ns = std::chrono::duration<double, std::nano>(t1 - t0).count() / frames;
	double instructions = (double)(gp.executed - before) / frames;
	printf("%-28s %8.0f ns/frame  %6.0f instructions/frame  %5.1f%% of a core at 1500 frames/s\n", name, ns, instructions,
		ns * 1500 / 1e7);
	Report(gp, frames);
}

}  // namespace

int main(int argc, char ** argv) {
	std::vector<uint8_t> image = ReadImage();
	if (image.empty()) {
		printf("set JSRF_DISC to the extracted disc\n");
		return 1;
	}
	int frames = argc > 1 ? atoi(argv[1]) : 3000;
	if (!reference::LoadImage(image)) return 1;
	Dsp56300 & reference = *reference::s_gp;
	if (!reference::SetReverb(reference::s_listenerI3dl2)) return 1;
	reference::ServiceStateLoad();

	std::vector<uint32_t> inputs(256 * BINS * BIN_SAMPLES);
	Input input;
	for (int frame = 0; frame < 256; frame++) input.Fill((uint32_t)frame, &inputs[(size_t)frame * BINS * BIN_SAMPLES]);

	static jet2audio::GpEngine engine, plain;
	CopyProcessor(reference, engine);
	CopyProcessor(reference, plain);
	plain.useKernels = false;

	const std::string only = argc > 2 ? argv[2] : "";
	for (int round = 0; round < (only.empty() ? 3 : 1); round++) {
		if (only.empty() || only == "interpreter") Time("Jet2 interpreter", reference, reference.x, inputs, frames);
		if (only.empty() || only == "plain") Time("engine, no native loops", plain, plain.x, inputs, frames);
		if (only.empty() || only == "engine") Time("engine", engine, engine.x, inputs, frames);
	}
}
