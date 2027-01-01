// The port's side of the mixer thread (sound_port.h): the Vita's clock and floating point mode, the effects' path, the
// run's options and the log. Only built for the Vita.
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>

#include <stdlib.h>

#include <SDL3/SDL_audio.h>
#include <jet2_platform.h>

#include "effects_path.h"
#include "gp_engine.h"
#include "host.h"
#include "sound_port.h"
#include "sound_timing.h"
#include "stream_watch.h"

namespace jet2audio {

void GpLogLine(const char * line) { HostLog("%s", line); }
}  // namespace jet2audio

// stream_watch.h's clock: microseconds since the process started.
extern "C" unsigned long long jet2_stream_now_us(void) { return sceKernelGetProcessTimeWide(); }

namespace jet2audio {

namespace sound {
namespace {

constexpr uint64_t REPORT_PERIOD_MICROS = 5000000, PACE_PERIOD_MICROS = 1000000;
constexpr unsigned FRAMES_PER_SECOND = 48000 / 32;  // host/sound.cpp's RATE and FRAME
// The wait for a thread that wants the mixer's lock: long enough to let one of a lower priority on this core run.
constexpr unsigned YIELD_MICROS = 50;
constexpr unsigned LOCK_HANDOVER_MICROS = 40;   // about what one voice takes to mix

SoundOptions s_options;
EffectsPath s_path;
SoundTiming s_timing(REPORT_PERIOD_MICROS, FRAMES_PER_SECOND);
PaceWatch s_pace(PACE_PERIOD_MICROS, FRAMES_PER_SECOND);
SoundTiming::Path s_frame;  // where this frame's speakers came from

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

const char * Name(EffectsMode mode) {
	return mode == EffectsMode::Engine ? "engine" : mode == EffectsMode::Direct ? "direct" : "auto";
}

// The first time the device's thread asks for samples.
void SDLCALL OnOutputThread(void *, SDL_AudioStream * stream, int, int) {
	jet2::place_current_thread(jet2::Role::SoundOutput);
	SDL_SetAudioStreamGetCallback(stream, nullptr, nullptr);
}

}  // namespace

void PlaceOutputThread(SDL_AudioStream * stream) { SDL_SetAudioStreamGetCallback(stream, OnOutputThread, nullptr); }

void StartMixerThread() {
	s_options = ParseSoundOptions(getenv("JET2_SOUND_TIMING"), getenv("JET2_SOUND_EFFECTS"));
	s_path.SetMode(s_options.effects);
	uint32_t fpscr = FlushDenormals();
	HostLog("sound: the port's DSP56300 engine and direct path; --sound-timing %s, --sound-effects %s; mixer FPSCR %08x",
		s_options.timing ? "on" : "off", Name(s_options.effects), (unsigned)fpscr);
}

void YieldToLockWaiter() { sceKernelDelayThread(YIELD_MICROS); }

// The waiter is on another core and already told, so this spins: a sleep would cost the mixer more than the waiter
// needs. It gives up after a while (a waiter that lost its core), and the lock is there again after the next voice.
void LetLockWaiterIn(const volatile int * waiting) {
	const uint64_t until = Now() + LOCK_HANDOVER_MICROS;
	while (*waiting && Now() < until) __asm__ volatile("yield");
}

void ImageLoaded(const ReverbChain & chain) { s_path.ImageLoaded(chain); }
void EffectDataWritten() { s_path.EffectDataWritten(); }
void Queued(int blocks) { s_path.Queued(blocks); }

bool Shortcut(const float * bins, float * speakers, GpEngine & gp, uint32_t reverbGainsWord, size_t delayLines, int room,
	uint32_t written) {
	const uint64_t alone = s_path.ReverbFrames(), dry = s_path.DryFrames();
	bool done = s_path.Shortcut(bins, speakers, gp, reverbGainsWord, delayLines, room, written);
	if (const char * line = s_path.Message()) HostLog("%s", line);
	if (done) s_frame = s_path.ReverbFrames() != alone ? SoundTiming::Path::ReverbAlone
		: s_path.DryFrames() != dry ? SoundTiming::Path::Dry : SoundTiming::Path::Direct;
	return done;
}

void EngineRan(const float * bins, const float * speakers) {
	s_path.EngineRan(bins, speakers);
	if (const char * line = s_path.Message()) HostLog("%s", line);
}

void FrameBegin() {
	s_frame = SoundTiming::Path::Engine;
	if (s_options.timing) s_timing.FrameBegin(Now());
}

void LockTaken() {
	if (s_options.timing) s_timing.LockTaken(Now());
}

void EffectsBegin() {
	if (s_options.timing) s_timing.EffectsBegin(Now());
}

void EffectsEnd(uint64_t instructionsExecuted) {
	if (s_options.timing) s_timing.EffectsEnd(Now(), instructionsExecuted);
}

// The reports are made here and not between blocks, so that they appear even when the mixer never catches up.
void FrameEnd() {
	uint64_t now = Now();
	char line[512];
	if (s_pace.Frame(now, line, sizeof line)) HostLog("%s", line);
	if (!s_options.timing) return;
	s_timing.FrameEnd(now, s_frame);
	if (s_timing.Report(now, line, sizeof line)) HostLog("%s", line);
}

void Underrun() {
	if (s_options.timing) s_timing.Underrun();
}

void ResamplerTableBuilt(double step, int taps) {
	HostLog("sound: a resampler table of %d taps for a step of %.3f is being built", taps, step);
}

}  // namespace sound
}  // namespace jet2audio
