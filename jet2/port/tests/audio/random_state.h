// Random registers and memory given alike to the interpreter and the engine, for the differential tests. Values are
// drawn to reach the edges: saturation, both roundings, scaling modes, modulo and bit-reversed addressing, addresses
// at and past the ends of memory.
#pragma once
#include <stdint.h>

#include "gp_engine.h"
#include "jet2_reference.h"

namespace audio_test {

class Random {
public:
	explicit Random(uint64_t seed) : state_(seed * 0x9E3779B97F4A7C15ULL + 1) {}
	uint32_t next() {
		state_ ^= state_ << 13;
		state_ ^= state_ >> 7;
		state_ ^= state_ << 17;
		return (uint32_t)(state_ >> 11);
	}
	uint32_t below(uint32_t n) { return next() % n; }
	bool chance(uint32_t percent) { return below(100) < percent; }
	// a 24-bit word, often near full scale or zero
	uint32_t word() {
		switch (below(8)) {
		case 0: return 0x7FFFFF - below(4);
		case 1: return (0x800000 + below(4)) & 0xFFFFFF;
		case 2: return below(16);
		case 3: return (0xFFFFFF - below(16)) & 0xFFFFFF;
		default: return next() & 0xFFFFFF;
		}
	}
	// a 56-bit accumulator, sign-extended
	int64_t accumulator() {
		uint64_t v = (uint64_t)next() << 32 ^ next();
		if (chance(50)) v = (uint64_t)((int64_t)(int32_t)next() << (below(3) * 12));
		if (chance(10)) v = 0;
		return jet2audio::Signed56((int64_t)v);
	}

private:
	uint64_t state_;
};

// Where the address registers point: mostly into X or Y memory, sometimes at the edges.
inline uint32_t RandomAddress(Random & random) {
	switch (random.below(12)) {
	case 0: return 0xC00 - random.below(40);      // into the mix bins' alias
	case 1: return 0x1000 - random.below(40);
	case 2: return Dsp56300::XSIZE - random.below(40);
	case 3: return Dsp56300::YSIZE - random.below(40);
	case 4: return random.next() & 0xFFFFFF;
	default: return random.below(Dsp56300::YSIZE);
	}
}

struct RegisterState {
	uint32_t g[64] = {};
	int64_t acc[2] = {};
	uint32_t ssh[16] = {}, ssl[16] = {};
};

// Random registers. modulo: whether some m registers are not linear; modes: whether the status register has scaling,
// saturation or rounding modes set.
inline RegisterState RandomRegisters(Random & random, bool modulo, bool modes) {
	RegisterState s;
	for (int code = 4; code <= 7; code++) s.g[code] = random.word();
	s.acc[0] = random.accumulator();
	s.acc[1] = random.accumulator();
	for (int i = 0; i < 8; i++) {
		s.g[jet2audio::REG_CODE_R0 + i] = RandomAddress(random);
		uint32_t n = random.chance(50) ? random.below(4) : random.below(70);
		if (random.chance(25)) n = (0 - n) & 0xFFFFFF;
		s.g[jet2audio::REG_CODE_N0 + i] = n;
		uint32_t m = 0xFFFFFF;
		if (modulo && random.chance(30)) {
			switch (random.below(5)) {
			case 0: m = 0; break;
			case 1: m = 0x8000 + random.below(100); break;
			default: m = random.below(random.chance(50) ? 64 : 2048); break;
			}
		}
		s.g[jet2audio::REG_CODE_M0 + i] = m;
	}
	uint32_t sr = random.next() & (jet2audio::SR_C | jet2audio::SR_V | jet2audio::SR_Z | jet2audio::SR_N |
		jet2audio::SR_U | jet2audio::SR_E | jet2audio::SR_L);
	sr |= 0x300;  // the interrupt mask, as after reset
	if (modes) {
		if (random.chance(30)) sr |= (random.below(4)) << 10;  // scaling
		if (random.chance(30)) sr |= jet2audio::SR_SM;
		if (random.chance(20)) sr |= jet2audio::SR_RM;
	}
	s.g[jet2audio::REG_CODE_SR] = sr;
	s.g[jet2audio::REG_CODE_OMR] = random.below(256);
	s.g[jet2audio::REG_CODE_SP] = random.below(16);
	s.g[jet2audio::REG_CODE_LA] = random.below(Dsp56300::PSIZE);
	s.g[jet2audio::REG_CODE_LC] = random.below(64);
	for (int i = 0; i < 16; i++) {
		s.ssh[i] = random.below(Dsp56300::PSIZE);
		s.ssl[i] = random.word();
	}
	return s;
}

inline void Apply(const RegisterState & s, Dsp56300 & reference, jet2audio::GpEngine & engine) {
	memcpy(reference.g, s.g, sizeof s.g);
	memcpy(engine.reg.r, s.g, sizeof s.g);
	for (int i = 0; i < 2; i++) reference.acc[i] = engine.reg.acc[i] = s.acc[i];
	memcpy(reference.ssh, s.ssh, sizeof s.ssh);
	memcpy(reference.ssl, s.ssl, sizeof s.ssl);
	memcpy(engine.reg.ssh, s.ssh, sizeof s.ssh);
	memcpy(engine.reg.ssl, s.ssl, sizeof s.ssl);
	engine.reg.flagPending = false;
	reference.failed = engine.failed = false;
}

inline void RandomMemory(Random & random, Dsp56300 & reference, jet2audio::GpEngine & engine) {
	for (uint32_t i = 0; i < Dsp56300::XSIZE; i++) reference.x[i] = engine.x[i] = random.word();
	for (uint32_t i = 0; i < Dsp56300::YSIZE; i++) reference.y[i] = engine.y[i] = random.word();
}

}  // namespace audio_test
