// The handlers of the translated instructions, and the choice of one for each. When a handler runs, reg.pc is already
// behind its instruction.
#include <utility>

#include "gp_engine.h"
#include "gp_flags.h"
#include "gp_kernels.h"
#include "gp_ops.h"

namespace jet2audio {
namespace {

constexpr uint32_t PERIPHERAL_PAGE = 0xFFFFC0;   // what the instructions with a short peripheral address reach

uint32_t * R(GpEngine & e) { return e.reg.r; }

// ReadRegister and WriteRegister, with the plain registers done here.
inline uint32_t Get(GpEngine & e, int code) { return PlainRegister(code) ? R(e)[code] : e.ReadRegister(code); }
inline void Put(GpEngine & e, int code, uint32_t word) {
	if (PlainRegister(code)) R(e)[code] = word & WORD_MASK;
	else e.WriteRegister(code, word);
}

// Where the instruction itself is.
inline uint32_t Place(const GpEngine & e, const Op & op) { return e.reg.pc - op.in.length; }

// The instruction's data ALU operation. False when there is none of its code.
bool Computed(GpEngine & e, const Op & op) {
	if (op.alu) op.alu(e);
	else e.Fail(Place(e, op), "a data ALU operation is not known");
	return op.alu != nullptr;
}
void Compute(GpEngine & e, const Op & op) { Computed(e, op); }

// ---------------------------------------------------------------- one move, or one operation

// The address of a move. The usual case, a register that counts by one or stays, is done here.
template <int MODE>
inline uint32_t MoveAddress(GpEngine & e, const Instruction & in) {
	constexpr int STEP = MODE == MODE_PLUS_1 ? 1 : MODE == MODE_MINUS_1 ? -1 : 0;
	if constexpr (STEP != 0 || MODE == MODE_PLAIN) {
		uint32_t & pointer = R(e)[REG_CODE_R0 + in.areg];
		if (R(e)[REG_CODE_M0 + in.areg] == WORD_MASK) {   // linear
			const uint32_t address = pointer;
			pointer = (address + STEP) & WORD_MASK;
			return address;
		}
	}
	return e.EffectiveAddress(MODE, in.areg, in.value);
}

template <int MODE>
void MoveFromMemory(GpEngine & e, const Op & op) {
	const uint32_t address = MoveAddress<MODE>(e, op.in);
	Put(e, op.in.data, e.Load(op.in.space, address));
}

template <int MODE>
void MoveToMemory(GpEngine & e, const Op & op) {
	const uint32_t address = MoveAddress<MODE>(e, op.in);
	e.Store(op.in.space, address, Get(e, op.in.data));
}

void MoveRegister(GpEngine & e, const Op & op) { Put(e, op.in.target, Get(e, op.in.source)); }
void MoveImmediate(GpEngine & e, const Op & op) { Put(e, op.in.data, op.in.value); }

// ---------------------------------------------------------------- moves beside an operation

// A transfer that takes its word before the data ALU works and gives it away after.
class Transfer {
public:
	// Between a register and a word of memory.
	void Memory(GpEngine & e, bool read, int data, int space, uint32_t address) {
		if (read) {
			ToRegister(data, e.ReadMemory(space, address));
		} else {
			to_ = To::Memory;
			place_ = address;
			space_ = space;
			word_ = e.ReadRegister(data);
		}
	}
	void ToRegister(int code, uint32_t word) {
		to_ = To::Register;
		place_ = code;
		word_ = word;
	}
	void FinishRegister(GpEngine & e) const {
		if (to_ == To::Register) e.WriteRegister((int)place_, word_);
	}
	void FinishMemory(GpEngine & e) const {
		if (to_ == To::Memory) e.WriteMemory(space_, place_, word_);
	}

private:
	enum class To : uint8_t { Nowhere, Register, Memory };
	To to_ = To::Nowhere;
	int space_ = 0;
	uint32_t place_ = 0, word_ = 0;   // the register's code or the address
};

// The operation of an "if" instruction. The plain form leaves the condition codes as they were.
void ComputeIf(GpEngine & e, const Op & op) {
	if (!e.Condition(op.in.condition)) return;   // (which has worked out the codes)
	const uint32_t codes = Status(e) & 0xFF;
	if (!Computed(e, op) || op.in.updateFlags) return;
	e.reg.flagPending = false;
	Status(e) = (Status(e) & ~0xFFu) | codes;
}

void Parallel(GpEngine & e, const Op & op) {
	const Instruction & in = op.in;
	Transfer first, second;
	switch (in.move) {
	case Move::None: case Move::IfCc: break;
	case Move::AddressUpdate: e.EffectiveAddress(in.mode, in.areg, 0); break;
	case Move::Register: first.ToRegister(in.target, e.ReadRegister(in.source)); break;
	case Move::Immediate: first.ToRegister(in.data, in.value); break;
	case Move::Absolute: first.Memory(e, in.read, in.data, in.space, in.value); break;
	case Move::Memory:
		first.Memory(e, in.read, in.data, in.space, e.EffectiveAddress(in.mode, in.areg, in.value));
		break;
	case Move::XY: {
		const uint32_t inX = e.EffectiveAddress(in.mode, in.areg, 0);
		const uint32_t inY = e.EffectiveAddress(in.yMode, in.yAreg, 0);
		first.Memory(e, in.read, in.data, SPACE_X, inX);
		second.Memory(e, in.yRead, in.yData, SPACE_Y, inY);
		break;
	}
	}
	if (in.move == Move::IfCc) return ComputeIf(e, op);
	if (!Computed(e, op)) return;
	first.FinishRegister(e);
	second.FinishRegister(e);
	first.FinishMemory(e);
	second.FinishMemory(e);
}

// ---------------------------------------------------------------- arithmetic with an operand in the instruction

// inc and dec. Saturation mode does not reach them.
void IncDec(GpEngine & e, const Op & op) {
	int64_t & a = e.reg.acc[op.in.accumulator];
	const bool down = op.in.negate;
	const int64_t sum = down ? a - 1 : a + 1;
	SetCarry(e, down ? BorrowOut(a, 1, sum) : CarryOut(a, 1, sum));
	a = Signed56(sum);
	SetFlags(e, a, a != sum);
}

void AluImmediate(GpEngine & e, const Op & op) {
	const uint32_t word = op.in.value & WORD_MASK;
	// a short immediate is a small number in A1; a whole word is a fraction like any other
	const int64_t operand = op.in.fraction ? FromWord(word) : (int64_t)word << 24;
	int64_t & a = e.reg.acc[op.in.accumulator];
	switch (op.in.operation) {
	case 0: a = Add(e, a, operand); break;
	case 2: SetMiddleWord(e, a, MiddleWord(a) | word); break;
	case 4: a = Subtract(e, a, operand); break;
	case 5: Subtract(e, a, operand); break;   // cmp
	case 6: SetMiddleWord(e, a, MiddleWord(a) & word); break;
	default: SetMiddleWord(e, a, MiddleWord(a) ^ word); break;
	}
}

// mpyi. Saturation mode does not reach it.
void MultiplyImmediate(GpEngine & e, const Op & op) {
	const int64_t product = Product(op.in.value, e.ReadRegister(op.in.source));
	int64_t & a = e.reg.acc[op.in.accumulator];
	a = op.in.negate ? -product : product;
	SetFlags(e, a);
}

// cmpu: the two lower parts of an accumulator against those of the other, or a word in A1, as unsigned numbers.
void Cmpu(GpEngine & e, const Op & op) {
	constexpr uint64_t LOWER_PARTS = (1ULL << 48) - 1;
	const int d = op.in.accumulator;
	uint64_t operand = 0;
	switch (op.in.operation) {
	case 0: operand = (uint64_t)e.reg.acc[1 - d] & LOWER_PARTS; break;
	case 4: operand = (uint64_t)R(e)[REG_CODE_X0] << 24; break;
	case 5: operand = (uint64_t)R(e)[REG_CODE_Y0] << 24; break;
	case 6: operand = (uint64_t)R(e)[REG_CODE_X1] << 24; break;
	case 7: operand = (uint64_t)R(e)[REG_CODE_Y1] << 24; break;
	}
	const uint64_t value = (uint64_t)e.reg.acc[d] & LOWER_PARTS;
	e.Sync();
	Status(e) &= ~(SR_N | SR_Z | SR_V);
	if (value == operand) Status(e) |= SR_Z;
	SetCarry(e, value < operand);
}

void ShiftImmediate(GpEngine & e, const Op & op) {
	e.reg.acc[op.in.otherAccumulator] = Shifted(e, e.reg.acc[op.in.accumulator], (int)op.in.count, op.in.left);
}
void ShiftRegister(GpEngine & e, const Op & op) {
	const int places = (int)(e.ReadRegister(op.in.source) & 0x3F);
	e.reg.acc[op.in.otherAccumulator] = Shifted(e, e.reg.acc[op.in.accumulator], places, op.in.left);
}

// lsl and lsr of A1 by a count of up to 31, with one more bit at the end where the last one goes: C.
void LogicalShift(GpEngine & e, const Op & op) {
	int64_t & a = e.reg.acc[op.in.accumulator];
	const uint64_t word = MiddleWord(a);
	if (op.in.left) {
		const uint64_t moved = word << op.in.count;
		SetMiddleWord(e, a, (uint32_t)moved & WORD_MASK);
		SetCarry(e, moved >> 24 & 1);
	} else {
		const uint64_t moved = word << 1 >> op.in.count;
		SetMiddleWord(e, a, (uint32_t)(moved >> 1));
		SetCarry(e, moved & 1);
	}
}

// ---------------------------------------------------------------- registers and peripherals

void Bad(GpEngine & e, const Op & op) { e.Fail(Place(e, op), "an instruction is not known"); }
void Nop(GpEngine &, const Op &) {}

// andi and ori: a byte of the status register (mr, ccr) or of the operating mode (com, eom).
void AndOr(GpEngine & e, const Op & op) {
	static constexpr struct { int code, shift; } BYTES[4] = {
		{ REG_CODE_SR, 8 }, { REG_CODE_SR, 0 }, { REG_CODE_OMR, 0 }, { REG_CODE_OMR, 8 },
	};
	const auto & byte = BYTES[op.in.operation];
	const uint32_t mask = op.in.value << byte.shift;
	e.Sync();
	if (op.in.wantSet) R(e)[byte.code] |= mask;
	else R(e)[byte.code] &= mask | ~(0xFFu << byte.shift);
}

// lua: an address register's next value, for another register. The first one stays.
void LuaDisplacement(GpEngine & e, const Op & op) {
	const int i = op.in.areg;
	e.WriteRegister(op.in.target, e.Moved(i, R(e)[REG_CODE_R0 + i], (int32_t)op.in.value));
}
void LuaUpdate(GpEngine & e, const Op & op) {
	uint32_t & pointer = R(e)[REG_CODE_R0 + op.in.areg];
	const uint32_t before = pointer;
	e.EffectiveAddress(op.in.mode, op.in.areg, 0);
	const uint32_t next = std::exchange(pointer, before);
	e.WriteRegister(op.in.target, next);
}

void ImmediateToControl(GpEngine & e, const Op & op) { Put(e, op.in.target, op.in.value); }

// movep
void PeripheralImmediate(GpEngine & e, const Op & op) {
	e.WriteMemory(op.in.space, PERIPHERAL_PAGE + op.in.peripheral, op.in.value);
}
void PeripheralRegister(GpEngine & e, const Op & op) {
	const uint32_t address = PERIPHERAL_PAGE + op.in.peripheral;
	if (op.in.read) e.WriteRegister(op.in.data, e.ReadMemory(op.in.space, address));
	else e.WriteMemory(op.in.space, address, e.ReadRegister(op.in.data));
}
void PeripheralMemory(GpEngine & e, const Op & op) {
	struct { int space; uint32_t address; } peripheral{ op.in.space, PERIPHERAL_PAGE + op.in.peripheral },
		memory{ op.in.memorySpace, e.EffectiveAddress(op.in.mode, op.in.areg, op.in.address) };
	const auto & from = op.in.read ? peripheral : memory;
	const auto & to = op.in.read ? memory : peripheral;
	e.WriteMemory(to.space, to.address, e.ReadMemory(from.space, from.address));
}

// A move between a register and x:(Rn + displacement) or y:.
template <bool READ>
void MoveDisplaced(GpEngine & e, const Op & op) {
	const uint32_t base = R(e)[REG_CODE_R0 + op.in.areg];
	const bool linear = R(e)[REG_CODE_M0 + op.in.areg] == WORD_MASK;
	const uint32_t address = linear ? (base + op.in.value) & WORD_MASK : e.Moved(op.in.areg, base, SignedWord(op.in.value));
	if constexpr (READ) Put(e, op.in.data, e.Load(op.in.space, address));
	else e.Store(op.in.space, address, Get(e, op.in.data));
}

// ---------------------------------------------------------------- program flow

bool Taken(GpEngine & e, const Op & op) {
	return op.in.condition == CONDITION_ALWAYS || e.Condition(op.in.condition);
}

// To `target`; a subroutine's return address and the status go on the stack.
void Go(GpEngine & e, const Op & op, uint32_t target) {
	if (op.in.subroutine) e.Push(e.reg.pc, e.ReadRegister(REG_CODE_SR));
	e.reg.pc = target;
}

void Jump(GpEngine & e, const Op & op) {
	if (Taken(e, op)) Go(e, op, op.in.value & WORD_MASK);
}

void JumpIndirect(GpEngine & e, const Op & op) {
	if (Taken(e, op)) Go(e, op, e.EffectiveAddress(op.in.mode, op.in.areg, 0));
}

void Rts(GpEngine & e, const Op &) {
	uint32_t status;
	e.Pop(e.reg.pc, status);
}

// The word a bit instruction looks at.
class BitWord {
public:
	BitWord(GpEngine & e, const Instruction & in) : e_(e), in_(in) {
		if (in.where == BitSource::Peripheral) address_ = PERIPHERAL_PAGE + in.data;
		if (in.where == BitSource::Absolute) address_ = in.data;
		if (in.where == BitSource::Effective) address_ = e.EffectiveAddress(in.mode, in.areg, 0);
		word = InRegister() ? e.ReadRegister(in.data) : e.ReadMemory(in.space, address_);
	}
	bool Bit() const { return word >> in_.bit & 1; }
	void Write(uint32_t changed) {
		if (InRegister()) e_.WriteRegister(in_.data, changed);
		else e_.WriteMemory(in_.space, address_, changed);
	}
	uint32_t word;

private:
	bool InRegister() const { return in_.where == BitSource::Register; }
	GpEngine & e_;
	const Instruction & in_;
	uint32_t address_ = 0;
};

// bclr, bset, bchg and btst: the bit as it was goes to C.
void BitOperation(GpEngine & e, const Op & op) {
	BitWord at(e, op.in);
	SetCarry(e, at.Bit());
	const uint32_t bit = 1u << op.in.bit;
	switch (op.in.operation) {
	case 0: at.Write(at.word & ~bit); break;
	case 1: at.Write(at.word | bit); break;
	case 2: at.Write(at.word ^ bit); break;
	}
}

// jclr, jset, jsclr, jsset, brclr and brset.
void JumpOnBit(GpEngine & e, const Op & op) {
	if (BitWord(e, op.in).Bit() == op.in.wantSet) Go(e, op, op.in.value & WORD_MASK);
}

void EndDo(GpEngine & e, const Op &) { e.LeaveLoop(); }

uint32_t LoopEnd(const Op & op, uint32_t at) {
	return op.in.relative ? (at + op.in.value) & WORD_MASK : op.in.value;
}

void Do(GpEngine & e, const Op & op) {
	const uint32_t last = LoopEnd(op, Place(e, op));
	const uint32_t count = op.in.countInRegister ? e.ReadRegister(op.in.source) : op.in.count;
	if (count == 0) {
		e.reg.pc = last + 1;
		return;
	}
	uint32_t * const r = R(e);
	e.Push(r[REG_CODE_LA], r[REG_CODE_LC]);
	e.Push(e.reg.pc, e.ReadRegister(REG_CODE_SR));
	r[REG_CODE_SR] |= SR_LF;
	r[REG_CODE_LA] = last;
	r[REG_CODE_LC] = count;
	if (!op.kernel || !e.useKernels || count > KERNEL_MAX_COUNT) return;
	op.kernel->run(e, count);
	e.LeaveLoop();
	e.reg.pc = last + 1;
	e.EndLoops();   // the body of a loop around this one may end here
}

void Rep(GpEngine & e, const Op & op) {
	const uint32_t at = e.reg.pc;
	if (at >= GpEngine::PSIZE) {
		e.Fail(Place(e, op), "a repeated instruction lies outside the program's memory");
		return;
	}
	uint32_t count = op.in.countInRegister ? e.ReadRegister(op.in.source) : op.in.count;
	const Op & repeated = e.Decoded(at);
	const uint32_t behind = at + repeated.in.length;
	for (; count != 0 && !e.failed; count--) {
		e.reg.pc = behind;
		repeated.run(e, repeated);
		e.executed++;
	}
	e.reg.pc = behind;
}

// ---------------------------------------------------------------- choosing

template <int... MODE>
Handler MemoryMoveFor(int mode, bool read, std::integer_sequence<int, MODE...>) {
	static constexpr Handler from[] = { &MoveFromMemory<MODE>... };
	static constexpr Handler to[] = { &MoveToMemory<MODE>... };
	return read ? from[mode] : to[mode];
}

Handler ParallelHandler(const Instruction & in) {
	if (in.alu == 0) {
		if (in.move == Move::Memory) return MemoryMoveFor(in.mode, in.read, std::make_integer_sequence<int, 8>{});
		if (in.move == Move::Register) return MoveRegister;
		if (in.move == Move::Immediate) return MoveImmediate;
	}
	return in.move == Move::None ? Compute : Parallel;
}

Handler HandlerFor(const Instruction & in) {
	switch (in.kind) {
	case Kind::Bad: return Bad;
	case Kind::Parallel: return ParallelHandler(in);
	case Kind::Nop: return Nop;
	case Kind::Rts: return Rts;
	case Kind::IncDec: return IncDec;
	case Kind::EndDo: return EndDo;
	case Kind::AndOr: return AndOr;
	case Kind::AluImmediate: return AluImmediate;
	case Kind::MultiplyImmediate: return MultiplyImmediate;
	case Kind::LuaDisplacement: return LuaDisplacement;
	case Kind::LuaUpdate: return LuaUpdate;
	case Kind::ImmediateToControl: return ImmediateToControl;
	case Kind::RegisterToRegister: return MoveRegister;
	case Kind::PeripheralImmediate: return PeripheralImmediate;
	case Kind::PeripheralRegister: return PeripheralRegister;
	case Kind::PeripheralMemory: return PeripheralMemory;
	case Kind::Cmpu: return Cmpu;
	case Kind::ShiftImmediate: return ShiftImmediate;
	case Kind::ShiftRegister: return ShiftRegister;
	case Kind::LogicalShiftImmediate: return LogicalShift;
	case Kind::Do: return Do;
	case Kind::Rep: return Rep;
	case Kind::Jump:
	case Kind::Branch: return Jump;
	case Kind::JumpIndirect: return JumpIndirect;
	case Kind::BranchOnBit:
	case Kind::JumpOnBit: return JumpOnBit;
	case Kind::BitOperation: return BitOperation;
	case Kind::MoveDisplacement: return in.read ? MoveDisplaced<true> : MoveDisplaced<false>;
	}
	return Bad;
}

}  // namespace

Op Translate(const uint32_t * p, uint32_t at) {
	Op op;
	const uint32_t next = at + 1 < GpEngine::PSIZE ? p[at + 1] : 0;
	op.in = Decode(p[at], next, at);
	op.run = HandlerFor(op.in);
	if (op.in.kind == Kind::Parallel) op.alu = AluFor(op.in.alu);
	if (op.in.kind == Kind::Do) {
		const uint32_t first = at + op.in.length, last = LoopEnd(op, at);
		if (last >= first && last < GpEngine::PSIZE) op.kernel = FindKernel(p, first, last);
	}
	return op;
}

}  // namespace jet2audio
