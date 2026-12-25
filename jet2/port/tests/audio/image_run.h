// Runs the user's effects image on the interpreter and on the engine alike, frame by frame, with synthetic mix-bin
// input and changes of the reverb's preset: shared by the bit-exactness test and the benchmark. One translation unit
// per program may include this (reference_image.h defines Jet2's globals).
#pragma once
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include <string>
#include <vector>

#include "gp_engine.h"
#include "random_state.h"
#include "reference_image.h"

namespace audio_test {

constexpr uint32_t PROCESS_ENTRY = 0x171, FRAME_BUDGET = 400000;  // as host/sound.cpp calls the program
constexpr uint32_t MIX_BINS = 0x1400, BINS = 32, BIN_SAMPLES = 32;

// $JSRF_DISC/Media/Sounds/dsstdfx.bin, or an empty vector.
inline std::vector<uint8_t> ReadImage() {
	std::vector<uint8_t> bytes;
	const char * disc = getenv("JSRF_DISC");
	if (!disc || !*disc) return bytes;
	std::string path = std::string(disc) + "/Media/Sounds/dsstdfx.bin";
	FILE * f = fopen(path.c_str(), "rb");
	if (!f) return bytes;
	fseek(f, 0, SEEK_END);
	bytes.resize((size_t)ftell(f));
	fseek(f, 0, SEEK_SET);
	if (fread(bytes.data(), 1, bytes.size(), f) != bytes.size()) bytes.clear();
	fclose(f);
	return bytes;
}

// Puts the engine in the state the reference processor is in.
inline void CopyProcessor(const Dsp56300 & from, jet2audio::GpEngine & to) {
	to.Reset();
	memcpy(to.x, from.x, sizeof to.x);
	memcpy(to.y, from.y, sizeof to.y);
	memcpy(to.p, from.p, sizeof to.p);
	to.scratch = from.scratch;
	memcpy(to.reg.r, from.g, sizeof from.g);
	to.reg.acc[0] = from.acc[0];
	to.reg.acc[1] = from.acc[1];
	memcpy(to.reg.ssh, from.ssh, sizeof from.ssh);
	memcpy(to.reg.ssl, from.ssl, sizeof from.ssl);
	to.reg.pc = from.pc;
	to.interrupts = from.interrupts;
	to.executed = from.executed;
	to.dma.next = from.dmaNext;
	to.dma.start = from.dmaStart;
	to.dma.control = from.dmaControl;
	to.dma.config = from.dmaConfig;
	to.CodeChanged();
}

// A reverb preset from the game's range of I3DL2 values, `index` choosing it.
inline reference::I3dl2Listener Preset(uint32_t index) {
	Random random(1000 + index);
	auto between = [&random](float low, float high) { return low + (high - low) * (float)random.below(1001) / 1000.0f; };
	reference::I3dl2Listener l = reference::s_listenerI3dl2;
	l.room = (LONG)between(-3000, 0);
	l.roomHF = (LONG)between(-6000, 0);
	l.roomRolloffFactor = between(0, 2);
	l.decayTime = between(0.1f, 7);
	l.decayHFRatio = between(0.1f, 2);
	l.reflections = (LONG)between(-4000, 0);
	l.reflectionsDelay = between(0, 0.3f);
	l.reverb = (LONG)between(-4000, 500);
	l.reverbDelay = between(0, 0.1f);
	l.diffusion = between(0, 100);
	l.density = between(0, 100);
	l.hfReference = between(1000, 12000);
	return l;
}

// The mix bins of one frame: per bin noise, a tone, full-scale bursts or silence, chosen afresh every few frames.
class Input {
public:
	void Fill(uint32_t frame, uint32_t * bins) {
		if (frame % 97 == 0) {
			for (uint32_t b = 0; b < BINS; b++) kind_[b] = random_.below(6);
			quiet_ = random_.chance(10);
		}
		for (uint32_t b = 0; b < BINS; b++) {
			for (uint32_t i = 0; i < BIN_SAMPLES; i++) {
				uint32_t v = 0;
				switch (quiet_ ? 0 : kind_[b]) {
				case 1: v = random_.next() & 0xFFFFFF; break;
				case 2: v = (uint32_t)(int32_t)(8000000.0 * sin((frame * BIN_SAMPLES + i) * 0.013 * (b + 1))) & 0xFFFFFF; break;
				case 3: v = random_.chance(50) ? 0x7FFFFF : 0x800000; break;
				case 4: v = random_.word(); break;
				case 5: v = (uint32_t)((int32_t)(random_.below(2000)) - 1000) & 0xFFFFFF; break;
				}
				bins[b * BIN_SAMPLES + i] = v;
			}
		}
	}

private:
	Random random_{ 99 };
	uint32_t kind_[BINS] = {};
	bool quiet_ = false;
};

// The host writes the reference processor's memories when it changes an effect's parameters (SetEffectData puts them
// into the scratch image, ServiceStateLoad copies them to X). This applies what `change` writes to the engine too.
template <class Change>
inline void HostWrites(const Dsp56300 & reference, jet2audio::GpEngine & engine, Change change) {
	std::vector<uint32_t> x(reference.x, reference.x + Dsp56300::XSIZE);
	std::vector<uint8_t> scratch = reference.scratch;
	change();
	for (uint32_t i = 0; i < Dsp56300::XSIZE; i++)
		if (reference.x[i] != x[i]) engine.x[i] = reference.x[i];
	for (size_t i = 0; i < scratch.size(); i++)
		if (reference.scratch[i] != scratch[i]) engine.scratch[i] = reference.scratch[i];
}

}  // namespace audio_test
