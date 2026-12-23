// Native code for the loop bodies the game's effects image runs most: vector copies and sums, one-pole filters,
// feedback delays, a modulated delay, a short FIR filter, a 4-tap mix matrix. A kernel is chosen when the DO
// instruction is translated, by a hash of the body's words, and runs the whole loop: registers, condition codes,
// memory, stack and instruction count end exactly as the interpreter's would (jet2/port/tests/audio compares them
// from random states). Kernels assume the loop's addresses are inside memory, as the program's are; a body that is not
// known, or a count no real effect uses, runs instruction by instruction.
#pragma once
#include <stdint.h>

namespace jet2audio {

class GpEngine;

constexpr uint32_t KERNEL_MAX_COUNT = 4096;  // a larger count runs instruction by instruction, under the budget

struct Kernel {
	void (*run)(GpEngine & e, uint32_t count);  // count >= 1; reg.pc is the body's first word
	uint64_t hash;                              // of the body's words (BodyHash)
	uint32_t length;                            // the body's words
	const char * name;
};

// FNV-1a over the body's words. The words are the user's game data; only their hashes are in this code.
uint64_t BodyHash(const uint32_t * words, uint32_t length);

// The kernel of the loop body p[first .. last], or nullptr.
const Kernel * FindKernel(const uint32_t * p, uint32_t first, uint32_t last);

// The kernels of each file.
extern const Kernel MIX_KERNELS[];
extern const uint32_t MIX_KERNEL_COUNT;
extern const Kernel DELAY_KERNELS[];
extern const uint32_t DELAY_KERNEL_COUNT;
extern const Kernel FILTER_KERNELS[];
extern const uint32_t FILTER_KERNEL_COUNT;

}  // namespace jet2audio
