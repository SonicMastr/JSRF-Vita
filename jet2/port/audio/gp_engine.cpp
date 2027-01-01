// The processor's registers, memory, addressing and program flow (gp_engine.h).
#include "gp_engine.h"

#include <algorithm>
#include <stdarg.h>
#include <stdio.h>

#include "gp_flags.h"
#include "gp_ops.h"

namespace jet2audio {
namespace {

constexpr uint32_t STACK_LEVELS = 16;
constexpr uint32_t LINEAR = 0xFFFFFF;            // a modifier register: addresses simply count
constexpr uint32_t STATUS_AT_RESET = 0xC00300;   // highest priority, all interrupts masked
constexpr uint32_t BACK_TO_HOST = 0xFFFFFF;      // no address of a program: Call's own return address

// The registers of the processor's surroundings, at the end of X memory.
constexpr uint32_t PERIPHERALS = 0xFFFF80;
enum : uint32_t {
	TIMER_CONTROL = 0xFFFFB0, TIMER_LOAD, TIMER_COMPARE, TIMER_COUNT,
	IDLE = 0xFFFFC4, INTERRUPTS,
	DMA_NEXT = 0xFFFFD4, DMA_START, DMA_CONTROL, DMA_CONFIG,
};

// Logs a line, unless `count` of its kind were logged before.
void Log(int & logged, int count, const char * format, ...) {
	if (logged >= count) return;
	logged++;
	char line[128];
	va_list values;
	va_start(values, format);
	vsnprintf(line, sizeof line, format, values);
	va_end(values);
	GpLogLine(line);
}

// The 24 bits of a word in the opposite order.
uint32_t Reversed(uint32_t word) {
	uint32_t reversed = 0;
	for (int bit = 0; bit < 24; bit++, word >>= 1) reversed = reversed << 1 | (word & 1);
	return reversed;
}

}  // namespace

GpEngine::GpEngine() : stopAt_(BACK_TO_HOST), ops_(new Op[PSIZE]) { Reset(); }

GpEngine::~GpEngine() { delete[] ops_; }

void GpEngine::Reset() {
	std::fill_n(x, XSIZE, 0);
	std::fill_n(y, YSIZE, 0);
	std::fill_n(p, PSIZE, 0);
	CodeChanged();
	reg = Registers{};
	reg.r[REG_CODE_SR] = STATUS_AT_RESET;
	std::fill_n(reg.r + REG_CODE_M0, 8, LINEAR);
	dma = DmaRegisters{};
	interrupts = 0;
	failed = false;
}

void GpEngine::CodeChanged() { std::fill_n(decoded_, PSIZE, 0); }

const Op & GpEngine::Decoded(uint32_t at) {
	Op & op = ops_[at];
	if (!decoded_[at]) {
		op = Translate(p, at);
		decoded_[at] = 1;
	}
	return op;
}

void GpEngine::Fail(uint32_t at, const char * why) {
	static int logged;
	Log(logged, 8, "sound effects: %s (at p:%04X, which holds %06X)", why, (unsigned)at,
		(unsigned)(at < PSIZE ? p[at] : 0));
	failed = true;
}

// ---------------------------------------------------------------- the status register's meaning

void GpEngine::Sync() {
	if (!reg.flagPending) return;
	reg.flagPending = false;
	uint32_t & sr = Status(*this);
	const int64_t result = reg.flagValue;
	// the word that the scaling mode moves out has its sign here
	const int sign = 47 + PointShift(sr);
	const int64_t fromSign = result >> sign, fromNext = result >> (sign - 1);
	uint32_t flags = 0;
	if (fromSign != 0 && fromSign != -1) flags |= SR_E;
	if (((fromSign ^ fromNext) & 1) == 0) flags |= SR_U;
	if (result < 0) flags |= SR_N;
	if (result == 0) flags |= SR_Z;
	sr = (sr & ~(SR_E | SR_U | SR_N | SR_Z)) | flags;
}

bool GpEngine::Condition(int code) {
	Sync();
	const uint32_t sr = Status(*this);
	const auto is = [sr](uint32_t flag) { return (sr & flag) != 0; };
	const bool less = is(SR_N) != is(SR_V);
	bool holds = false;
	switch (code & 7) {   // the codes from 8 on, by their names; the lower eight are their opposites
	case 0: holds = is(SR_C); break;                               // cs
	case 1: holds = less; break;                                   // lt
	case 2: holds = is(SR_Z); break;                               // eq
	case 3: holds = is(SR_N); break;                               // mi
	case 4: holds = is(SR_Z) || (sr & (SR_U | SR_E)) == 0; break;  // nr
	case 5: holds = is(SR_E); break;                               // es
	case 6: holds = is(SR_L); break;                               // ls
	case 7: holds = is(SR_Z) || less; break;                       // le
	}
	return holds == (code >= 8);
}

int64_t GpEngine::Round(int64_t accumulator) {
	const uint32_t sr = Status(*this);
	const int64_t lowestBit = 1LL << (24 + PointShift(sr));   // of the word that is moved out
	return Signed56(RoundTo(lowestBit, accumulator, (sr & SR_RM) == 0));
}

uint32_t GpEngine::MoveOut(int64_t accumulator) {
	uint32_t & sr = Status(*this);
	const int64_t value = Scaled(accumulator, PointShift(sr));
	if (FitsIn48(value)) return MiddleWord(value);
	sr |= SR_L;
	return NearestWord(value);
}

// ---------------------------------------------------------------- registers

uint32_t GpEngine::ReadRegister(int code) {
	if (PlainRegister(code)) return reg.r[code];
	const uint32_t top = reg.r[REG_CODE_SP] % STACK_LEVELS;
	switch (code) {
	case REG_CODE_A0: case REG_CODE_B0: return (uint32_t)reg.acc[code & 1] & WORD_MASK;
	case REG_CODE_A1: case REG_CODE_B1: return MiddleWord(reg.acc[code & 1]);
	// the processor would repeat A2's sign in the word's upper bits; Jet2's interpreter does not
	case REG_CODE_A2: case REG_CODE_B2: return (uint32_t)(reg.acc[code & 1] >> 48) & 0xFF;
	case REG_CODE_A: case REG_CODE_B: return MoveOut(reg.acc[code & 1]);
	case REG_CODE_SR: Sync(); break;
	case REG_CODE_SSL: return reg.ssl[top];
	case REG_CODE_SSH:   // takes the level off the stack
		reg.r[REG_CODE_SP] = (top + STACK_LEVELS - 1) % STACK_LEVELS;
		return reg.ssh[top];
	}
	return reg.r[code];
}

void GpEngine::WriteRegister(int code, uint32_t word) {
	word &= WORD_MASK;
	if (PlainRegister(code)) {
		reg.r[code] = word;
		return;
	}
	int64_t & accumulator = reg.acc[code & 1];
	uint32_t & sp = reg.r[REG_CODE_SP];
	switch (code) {
	case REG_CODE_A: case REG_CODE_B: accumulator = FromWord(word); break;
	case REG_CODE_A0: case REG_CODE_B0: accumulator = (accumulator >> 24) * (1LL << 24) + word; break;
	case REG_CODE_A1: case REG_CODE_B1: accumulator = WithMiddleWord(accumulator, word); break;
	case REG_CODE_A2: case REG_CODE_B2: {
		const int64_t low48 = accumulator & ((1LL << 48) - 1);
		accumulator = (int8_t)word * (1LL << 48) + low48;
		break;
	}
	case REG_CODE_SP: sp = word % STACK_LEVELS; break;
	case REG_CODE_SSL: reg.ssl[sp % STACK_LEVELS] = word; break;
	case REG_CODE_SSH:   // puts a level on the stack
		sp = (sp + 1) % STACK_LEVELS;
		reg.ssh[sp] = word;
		break;
	case REG_CODE_SR:
		reg.flagPending = false;   // overwritten
		[[fallthrough]];
	default: reg.r[code] = word;
	}
}

// ---------------------------------------------------------------- memory

uint32_t GpEngine::ReadMemory(int space, uint32_t address) {
	if (const uint32_t * word = DataWord(space, address)) return *word;
	if (space == SPACE_P && address < PSIZE) return p[address];
	if (space == SPACE_X && address >= PERIPHERALS) return ReadPeripheral(address);
	Fail(reg.pc, "a program reads where no memory is");
	return 0;
}

void GpEngine::WriteMemory(int space, uint32_t address, uint32_t word) {
	word &= WORD_MASK;
	if (uint32_t * to = DataWord(space, address)) {
		*to = word;
	} else if (space == SPACE_P && address < PSIZE) {
		p[address] = word;
		CodeChanged();
	} else if (space == SPACE_X && address >= PERIPHERALS) {
		WritePeripheral(address, word);
	} else {
		Fail(reg.pc, "a program writes where no memory is");
	}
}

uint32_t GpEngine::ReadPeripheral(uint32_t address) {
	switch (address) {
	case TIMER_COUNT: return (uint32_t)executed & WORD_MASK;   // of cycles; an instruction is one here
	case INTERRUPTS: return interrupts;
	case DMA_NEXT: return dma.next;
	case DMA_START: return dma.start;
	case DMA_CONTROL: return dma.control;
	case DMA_CONFIG: return dma.config;
	}
	static int logged;
	Log(logged, 4, "sound effects: a program reads the register x:%06X, which is not implemented", (unsigned)address);
	return 0;
}

void GpEngine::WritePeripheral(uint32_t address, uint32_t word) {
	switch (address) {
	case TIMER_CONTROL: case TIMER_LOAD: case TIMER_COMPARE: return;   // the timer always runs
	case IDLE: return;                                                // the program has nothing more to do
	case INTERRUPTS: interrupts &= ~word; return;                     // those read are taken back
	case DMA_NEXT: dma.next = word; return;
	case DMA_START: dma.start = word; return;
	case DMA_CONTROL: CommandDma(word & 7); return;
	case DMA_CONFIG: dma.config = word; return;
	}
	static int logged;
	Log(logged, 4, "sound effects: a program writes %06X to the register x:%06X, which is not implemented",
		(unsigned)word, (unsigned)address);
}

// ---------------------------------------------------------------- addresses

uint32_t GpEngine::Moved(int i, uint32_t address, int32_t step) {
	const uint32_t modifier = reg.r[REG_CODE_M0 + i];
	if (modifier >= 0x8000) return (address + (uint32_t)step) & WORD_MASK;
	// reverse carry: a sum in which the carries run down, for the order of a Fourier transform
	if (modifier == 0) return Reversed((Reversed(address) + Reversed((uint32_t)step)) & WORD_MASK);
	// a ring of modifier + 1 words, which starts at a multiple of the next power of two
	const int32_t words = (int32_t)modifier + 1;
	uint32_t block = 2;
	while (block < (uint32_t)words) block *= 2;
	const uint32_t start = address & ~(block - 1);
	int32_t place = (int32_t)(address - start) + step;
	// steps are shorter than the ring as a rule, and the Vita's processor has no division
	if (place < 0) place += words;
	else if (place >= words) place -= words;
	if (place < 0 || place >= words) place = (place % words + words) % words;
	return (start + (uint32_t)place) & WORD_MASK;
}

uint32_t GpEngine::EffectiveAddress(int mode, int i, uint32_t absolute) {
	if (mode == MODE_ABSOLUTE) return absolute;
	uint32_t & pointer = reg.r[REG_CODE_R0 + i];
	const uint32_t before = pointer;
	if (mode == MODE_PLAIN) return before;
	int32_t step = SignedWord(reg.r[REG_CODE_N0 + i]);
	if (mode == MODE_MINUS_N) step = -step;
	if (mode == MODE_PLUS_1) step = 1;
	if (mode == MODE_MINUS_1 || mode == MODE_MINUS_1_BEFORE) step = -1;
	const uint32_t moved = Moved(i, before, step);
	if (mode == MODE_INDEXED) return moved;
	pointer = moved;
	return mode == MODE_MINUS_1_BEFORE ? moved : before;
}

// ---------------------------------------------------------------- program flow

void GpEngine::Push(uint32_t high, uint32_t low) {
	WriteRegister(REG_CODE_SSH, high);
	WriteRegister(REG_CODE_SSL, low);
}

void GpEngine::Pop(uint32_t & high, uint32_t & low) {
	low = ReadRegister(REG_CODE_SSL);
	high = ReadRegister(REG_CODE_SSH);
}

void GpEngine::LeaveLoop() {
	uint32_t body, status;
	Pop(body, status);
	uint32_t & sr = reg.r[REG_CODE_SR];
	sr = (sr & ~SR_LF) | (status & SR_LF);   // set when there is a loop around this one
	Pop(reg.r[REG_CODE_LA], reg.r[REG_CODE_LC]);
}

void GpEngine::EndLoops() {
	uint32_t * const r = reg.r;
	// more than one loop may end at the same word
	while ((r[REG_CODE_SR] & SR_LF) && reg.pc == r[REG_CODE_LA] + 1) {
		if (r[REG_CODE_LC] > 1) {
			r[REG_CODE_LC]--;
			reg.pc = reg.ssh[r[REG_CODE_SP] % STACK_LEVELS];   // the body's first word
			return;
		}
		LeaveLoop();
	}
}

void GpEngine::Run(uint64_t limit) {
	while (reg.pc != BACK_TO_HOST && reg.pc != stopAt_ && !failed) {
		const uint32_t at = reg.pc;
		if (at >= PSIZE) {
			Fail(at, "a program left its memory");
			return;
		}
		if (executed > limit) {
			Fail(at, "a program does not end");
			return;
		}
		const Op & op = decoded_[at] ? ops_[at] : Decoded(at);
		const uint32_t next = at + op.in.length;
		reg.pc = next;
		op.run(*this, op);
		executed++;
		// a loop's end counts when the program comes to it, not when it jumps there; rep comes to it by itself
		if ((reg.r[REG_CODE_SR] & SR_LF) && (reg.pc == next || op.in.kind == Kind::Rep)) EndLoops();
	}
}

bool GpEngine::Call(uint32_t entry, uint64_t budget) {
	failed = false;
	Push(BACK_TO_HOST, ReadRegister(REG_CODE_SR));
	reg.pc = entry;
	Run(executed + budget);
	if (failed) {   // somewhere in the program: the next call starts without its loops and returns
		reg.r[REG_CODE_SP] = 0;
		reg.r[REG_CODE_SR] &= ~SR_LF;
	}
	return !failed;
}

bool GpEngine::CallRange(uint32_t entry, uint32_t end, uint64_t budget) {
	const uint32_t depth = ReadRegister(REG_CODE_SP);
	stopAt_ = end;
	const bool ran = Call(entry, budget);
	stopAt_ = BACK_TO_HOST;
	if (ran) reg.r[REG_CODE_SP] = depth;   // without the return address Call pushed, which nothing popped
	return ran;
}

void GpEngine::Step(uint32_t at) {
	const Op & op = Decoded(at);
	reg.pc = at + op.in.length;
	op.run(*this, op);
}

}  // namespace jet2audio
