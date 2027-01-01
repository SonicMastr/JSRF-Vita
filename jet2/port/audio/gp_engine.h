// The sound effects' processor on the PS Vita. The console's MCPX has a DSP56300 (its "global processor") that runs a
// program from the game's disc over every 32 samples of the mix: the reverb, the filters, the compressor. Jet2 ships an
// interpreter of it, and this is our replacement for the Vita.
//
// The program is read from the user's disc at run time. Each of its instructions is translated when it is first met,
// into a call of one of our handlers (gp_decode.cpp chooses what it means, gp_ops.cpp what runs it), and the loops
// that take most of the time run as native code (gp_kernels.h). The results are the interpreter's to the last bit:
// jet2/port/tests/audio runs both and compares everything a program could see.
//
// GpEngine stands where Jet2's sound.cpp expects its own class, so what that file uses keeps the name and meaning it
// has there; the rest is ours.
#pragma once
#include <stdint.h>
#include <string.h>

#include <vector>

#include "gp_decode.h"
#include "gp_math.h"

namespace jet2audio {

struct Op;

// Takes a line about something the engine cannot do. The program that links the engine provides it.
void GpLogLine(const char * line);

// The status register's bits (DSP56300 Family Manual, 5.4.1.2).
constexpr uint32_t SR_C = 1 << 0;    // carry
constexpr uint32_t SR_V = 1 << 1;    // overflow
constexpr uint32_t SR_Z = 1 << 2;    // zero
constexpr uint32_t SR_N = 1 << 3;    // negative
constexpr uint32_t SR_U = 1 << 4;    // unnormalized: the two highest bits of the word are the same
constexpr uint32_t SR_E = 1 << 5;    // extension: A2 holds more than the sign
constexpr uint32_t SR_L = 1 << 6;    // limit: something was saturated or lost since the program last cleared this
constexpr uint32_t SR_S = 3 << 10;   // the scaling mode
constexpr uint32_t SR_LF = 1 << 15;  // a DO loop is running
constexpr uint32_t SR_SM = 1 << 20;  // saturation mode
constexpr uint32_t SR_RM = 1 << 21;  // rounding mode: the middle goes up, not to the even word

// How many places the scaling mode moves the point of an accumulator up: 1, -1 or 0.
inline int PointShift(uint32_t sr) {
	switch ((sr & SR_S) >> 10) {
	case 1: return 1;    // scale down
	case 2: return -1;   // scale up
	default: return 0;
	}
}
// The accumulator as that mode moves it out.
inline int64_t Scaled(int64_t accumulator, int pointShift) {
	return pointShift < 0 ? accumulator * 2 : accumulator >> pointShift;
}

// The memories, as the instructions tell them apart.
enum Space : int { SPACE_X = 0, SPACE_Y = 1, SPACE_P = 2 };

// The addressing modes, by their code: address register Rn, moved on by its Nn or by 1 after it was used, or before.
enum AddressingMode : int {
	MODE_MINUS_N, MODE_PLUS_N, MODE_MINUS_1, MODE_PLUS_1,
	MODE_PLAIN,      // Rn stays
	MODE_INDEXED,    // Rn + Nn, and Rn stays
	MODE_ABSOLUTE,   // the address is in the instruction
	MODE_MINUS_1_BEFORE,
};

struct Registers {
	uint32_t r[64] = {};                 // by their code in the instructions, the accumulators' parts left out
	int64_t acc[2] = {};                 // A and B
	uint32_t ssh[16] = {}, ssl[16] = {};  // the stack: return addresses and status, loops
	uint32_t pc = 0;
	int64_t flagValue = 0;               // the last arithmetic result, while its E, U, N and Z are not worked out
	bool flagPending = false;
};
// Whether a register is a plain word of Registers::r. The others are the accumulators' parts, the status register
// (part of which may be pending) and those with the stack behind them.
inline bool PlainRegister(int code) {
	const bool accumulator = code >= REG_CODE_A0 && code <= REG_CODE_B;
	return !accumulator && code < REG_CODE_SR;
}

// The DMA engine's registers, in the processor's X memory.
struct DmaRegisters {
	uint32_t next = 0;     // the address of the next node of the list, or its end
	uint32_t start = 0;    // written by the programs, without an effect here
	uint32_t control = 0;  // the state: the DMA_ bits
	uint32_t config = 0;   // written by the programs, without an effect here
};
constexpr uint32_t DMA_FROZEN = 0x08, DMA_RUNNING = 0x10, DMA_STOPPED = 0x20;

// A circular buffer of the scratch memory that the DMA wrote into: one of the effects' delay lines.
struct ScratchLine {
	uint32_t base, size;  // its bytes
	uint32_t item;        // the bytes of one of its words
};

class GpEngine {
public:
	// ---------------- what Jet2's sound.cpp uses ----------------
	static constexpr uint32_t XSIZE = 0x1800;  // words of X memory
	static constexpr uint32_t YSIZE = 0x800;   // of Y memory
	static constexpr uint32_t PSIZE = 0x1000;  // of program memory
	uint32_t x[XSIZE], y[YSIZE], p[PSIZE];
	std::vector<uint8_t> scratch;   // the memory outside the processor, which only its DMA engine reaches
	uint32_t interrupts = 0;        // what the processor is told of; here only DMA_FINISHED
	uint64_t executed = 0;          // instructions, those of the native loops included

	GpEngine();
	~GpEngine();
	GpEngine(const GpEngine &) = delete;
	GpEngine & operator=(const GpEngine &) = delete;

	void Reset();
	void CodeChanged();             // whoever writes to p says so
	// Runs the subroutine at `entry`. False when it has not returned after `budget` instructions, or came to one the
	// engine does not know.
	bool Call(uint32_t entry, uint64_t budget);
	// The same for a stretch of a program that does not end in a return: runs until the program comes to `end`.
	bool CallRange(uint32_t entry, uint32_t end, uint64_t budget);
	// Runs the list of DMA transfers at X address `address`, as a program starts one and waits for it.
	void RunList(uint32_t address);
	std::vector<ScratchLine> * lineRecord = nullptr;   // notes the circular buffers the DMA writes into, each once
	uint32_t ReadX(uint32_t address) { return ReadMemory(SPACE_X, address); }
	void WriteX(uint32_t address, uint32_t word) { WriteMemory(SPACE_X, address, word); }

	// ---------------- for the tests and the counters ----------------
	bool useKernels = true;         // the native loops may be turned off to compare them with the instructions
	uint64_t kernelSkipped = 0;     // of `executed`, the instructions that native loops stood for
	uint64_t dmaWords = 0;          // moved by the DMA engine
	Registers reg;
	DmaRegisters dma;
	bool failed = false;

	void Step(uint32_t at);         // the one instruction at p[at]
	void Sync();                    // works out E, U, N and Z

	// ---------------- for the engine's other files ----------------
	static constexpr uint32_t DMA_FINISHED = 0x80;   // in `interrupts`

	uint32_t ReadRegister(int code);
	void WriteRegister(int code, uint32_t word);

	uint32_t ReadMemory(int space, uint32_t address);
	void WriteMemory(int space, uint32_t address, uint32_t word);
	// The mix bins are in X memory twice: at $1400, where the mixer writes them, and at $C00, where the programs
	// find them.
	static constexpr uint32_t BINS_SEEN = 0xC00, BINS = 0x1400, BIN_WORDS = 0x400;
	static uint32_t XIndex(uint32_t address) {
		const bool bins = address - BINS_SEEN < BIN_WORDS;
		return bins ? address + (BINS - BINS_SEEN) : address;
	}
	// Where a word of X or Y memory is kept; null for an address with something else behind it, or nothing.
	uint32_t * DataWord(int space, uint32_t address) {
		if (space == SPACE_X) return address < XSIZE ? &x[XIndex(address)] : nullptr;
		return space == SPACE_Y && address < YSIZE ? &y[address] : nullptr;
	}
	// ReadMemory and WriteMemory, made for the data of the loops.
	uint32_t Load(int space, uint32_t address) {
		const uint32_t * word = DataWord(space, address);
		return word ? *word : ReadMemory(space, address);
	}
	void Store(int space, uint32_t address, uint32_t word) {
		if (uint32_t * to = DataWord(space, address)) *to = word & WORD_MASK;
		else WriteMemory(space, address, word);
	}

	uint32_t MoveOut(int64_t accumulator);    // an accumulator read as one word; L when it does not fit
	int64_t Round(int64_t accumulator);       // to a word, as the status register's modes have it
	bool Condition(int code);                 // whether a condition code of the jumps holds

	// Address `address` moved on by `step`, in the way modifier register `i` says.
	uint32_t Moved(int i, uint32_t address, int32_t step);
	// The address of an addressing mode with address register `i`, which the mode may move on. `absolute` is the
	// address in the instruction, for the mode that has one.
	uint32_t EffectiveAddress(int mode, int i, uint32_t absolute);

	void Push(uint32_t high, uint32_t low);
	void Pop(uint32_t & high, uint32_t & low);
	void EndLoops();                          // when the program came to the end of a DO loop's body
	void LeaveLoop();                         // back to what ran around the loop

	const Op & Decoded(uint32_t at);
	void Fail(uint32_t at, const char * why);

private:
	void Run(uint64_t limit);
	uint32_t stopAt_;                         // where CallRange ends
	uint32_t ReadPeripheral(uint32_t address);
	void WritePeripheral(uint32_t address, uint32_t word);
	void CommandDma(uint32_t command);        // gp_dma.cpp
	void RunDma();

	Op * ops_;                                // the translation of p
	uint8_t decoded_[PSIZE];                  // which of it is there
};

}  // namespace jet2audio
