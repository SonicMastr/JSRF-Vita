// Native code for the loop bodies the game's effects image runs most. A kernel is chosen when the DO instruction is
// translated, by a hash of the body's words, and runs the whole loop: the registers, flags, memory and instruction
// count end exactly as the interpreter's would (jet2/port/tests/audio compares them from random states). A body that
// is not known, or a state a kernel does not cover, runs instruction by instruction.
#pragma once
#include <stdint.h>

namespace jet2audio {

class GpEngine;

struct Kernel {
	// Runs `count` iterations (count >= 1) of the body and returns true, or does nothing and returns false.
	bool (*run)(GpEngine & e, uint32_t count);
	uint64_t hash;      // of the body's words (BodyHash)
	uint32_t length;    // the body's words
	const char * name;
};

// FNV-1a over the body's words.
uint64_t BodyHash(const uint32_t * words, uint32_t length);

// The kernel of the loop body p[first .. last], or nullptr.
const Kernel * FindKernel(const uint32_t * p, uint32_t first, uint32_t last);

}  // namespace jet2audio
