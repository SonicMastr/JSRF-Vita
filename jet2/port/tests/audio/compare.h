// The whole visible state of the interpreter and of our engine, compared. Returns the first difference in words.
#pragma once
#include <stdio.h>

#include <string>

#include "gp_engine.h"
#include "jet2_reference.h"

namespace audio_test {

inline std::string Difference(const char * what, int index, unsigned long long reference, unsigned long long engine) {
	char line[128];
	snprintf(line, sizeof line, "%s[%d]: interpreter %llX, engine %llX", what, index, reference, engine);
	return line;
}

// "" when the two are the same. The engine's condition codes are brought up to date first.
inline std::string Compare(const Dsp56300 & reference, jet2audio::GpEngine & engine, bool memories = true,
	bool scratch = false) {
	engine.Sync();
	for (int i = 0; i < 64; i++)
		if (reference.g[i] != engine.reg.r[i]) return Difference("register", i, reference.g[i], engine.reg.r[i]);
	for (int i = 0; i < 2; i++)
		if (reference.acc[i] != engine.reg.acc[i])
			return Difference("accumulator", i, (unsigned long long)reference.acc[i], (unsigned long long)engine.reg.acc[i]);
	for (int i = 0; i < 16; i++) {
		if (reference.ssh[i] != engine.reg.ssh[i]) return Difference("ssh", i, reference.ssh[i], engine.reg.ssh[i]);
		if (reference.ssl[i] != engine.reg.ssl[i]) return Difference("ssl", i, reference.ssl[i], engine.reg.ssl[i]);
	}
	if (reference.pc != engine.reg.pc) return Difference("pc", 0, reference.pc, engine.reg.pc);
	if (reference.failed != engine.failed) return Difference("failed", 0, reference.failed, engine.failed);
	if (reference.executed != engine.executed) return Difference("executed", 0, reference.executed, engine.executed);
	if (reference.interrupts != engine.interrupts) return Difference("interrupts", 0, reference.interrupts, engine.interrupts);
	if (reference.dmaNext != engine.dma.next) return Difference("dma.next", 0, reference.dmaNext, engine.dma.next);
	if (reference.dmaStart != engine.dma.start) return Difference("dma.start", 0, reference.dmaStart, engine.dma.start);
	if (reference.dmaControl != engine.dma.control) return Difference("dma.control", 0, reference.dmaControl, engine.dma.control);
	if (reference.dmaConfig != engine.dma.config) return Difference("dma.config", 0, reference.dmaConfig, engine.dma.config);
	if (memories) {
		for (uint32_t i = 0; i < Dsp56300::XSIZE; i++)
			if (reference.x[i] != engine.x[i]) return Difference("x", (int)i, reference.x[i], engine.x[i]);
		for (uint32_t i = 0; i < Dsp56300::YSIZE; i++)
			if (reference.y[i] != engine.y[i]) return Difference("y", (int)i, reference.y[i], engine.y[i]);
		for (uint32_t i = 0; i < Dsp56300::PSIZE; i++)
			if (reference.p[i] != engine.p[i]) return Difference("p", (int)i, reference.p[i], engine.p[i]);
	}
	if (scratch) {
		if (reference.scratch.size() != engine.scratch.size()) return "scratch sizes differ";
		for (size_t i = 0; i < reference.scratch.size(); i++)
			if (reference.scratch[i] != engine.scratch[i])
				return Difference("scratch", (int)i, reference.scratch[i], engine.scratch[i]);
	}
	return "";
}

}  // namespace audio_test
