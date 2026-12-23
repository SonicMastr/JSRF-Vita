// The port's side of the mixer thread (sound_port.h): the Vita's clock and floating point mode, the options from
// jet2.cfg and the log. Only built for the Vita.
#include <jet2_platform.h>

#include <psp2/kernel/processmgr.h>

#include <stdlib.h>

#include "gp_engine.h"
#include "host.h"
#include "sound_port.h"
#include "sound_timing.h"

namespace jet2audio {

void GpLogLine(const char * line) { HostLog("%s", line); }

namespace sound {
namespace {

constexpr const char * CONFIG = "ux0:data/jsrf/jet2.cfg";  // the file the platform's entry reads
constexpr uint64_t REPORT_PERIOD_MICROS = 5000000;
constexpr unsigned FRAMES_PER_SECOND = 48000 / 32;  // host/sound.cpp's RATE and FRAME

SoundOptions s_options;
SoundTiming s_timing(REPORT_PERIOD_MICROS, FRAMES_PER_SECOND);

uint64_t Now() { return sceKernelGetProcessTimeWide(); }  // microseconds since the process started

// Denormals to zero and NaNs as the default NaN (FPSCR bits 24 FZ and 25 DN, "RunFast" mode on the Cortex-A9's VFP),
// so that the decaying tails of the voices' filters and of the limiter cost no more than other samples. ARM
// architecture, not a Vita document; NEON always works this way. The effects processor is integer arithmetic and does
// not depend on it.
uint32_t FlushDenormals() {
	uint32_t fpscr = 0;
#ifdef __arm__
	__asm__ volatile("vmrs %0, fpscr" : "=r"(fpscr));
	fpscr |= (1u << 24) | (1u << 25);
	__asm__ volatile("vmsr fpscr, %0" : : "r"(fpscr));
#endif
	return fpscr;
}

}  // namespace

void StartMixerThread() {
	jet2::Config config;
	jet2::read_config(CONFIG, config);
	s_options = ParseSoundOptions(config.other, getenv("JET2_SOUND_TIMING"), getenv("JET2_SOUND_EFFECTS"));
	uint32_t fpscr = FlushDenormals();
	HostLog("sound: the port's DSP56300 engine; --sound-timing %s, --sound-effects %s; mixer FPSCR %08x",
		s_options.timing ? "on" : "off", s_options.effects ? "on" : "off", (unsigned)fpscr);
}

bool EffectsEnabled() { return s_options.effects; }

void FrameBegin() {
	if (s_options.timing) s_timing.FrameBegin(Now());
}

void EffectsBegin() {
	if (s_options.timing) s_timing.EffectsBegin(Now());
}

void EffectsEnd(uint64_t instructionsExecuted) {
	if (s_options.timing) s_timing.EffectsEnd(Now(), instructionsExecuted);
}

// The report is made here and not between blocks, so that it appears even when the mixer never catches up.
void FrameEnd() {
	if (!s_options.timing) return;
	uint64_t now = Now();
	s_timing.FrameEnd(now);
	char line[512];
	if (s_timing.Report(now, line, sizeof line)) HostLog("%s", line);
}

void Underrun() {
	if (s_options.timing) s_timing.Underrun();
}

}  // namespace sound
}  // namespace jet2audio
