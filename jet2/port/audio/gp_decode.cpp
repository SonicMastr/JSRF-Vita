// The DSP56300 decoder (gp_decode.h). The instruction formats are matched in a fixed order, because some patterns
// overlap: the first format that fits decides, even when it then finds the word invalid.
#include "gp_decode.h"
#include "gp_math.h"

namespace jet2audio {
namespace {

struct Word {
	uint32_t w, next, at;

	uint32_t bits(int high, int low) const { return (w >> low) & ((1u << (high - low + 1)) - 1); }
	bool bit(int n) const { return (w >> n) & 1; }
	bool is(uint32_t mask, uint32_t match) const { return (w & mask) == match; }
	// the second word as a displacement relative to this instruction
	uint32_t relative() const { return (at + SignedWord(next)) & 0xFFFFFF; }
};

// The registers selected by two-bit fields.
constexpr uint8_t X_DATA[4] = { REG_CODE_X0, REG_CODE_X1, REG_CODE_A, REG_CODE_B };
constexpr uint8_t Y_DATA[4] = { REG_CODE_Y0, REG_CODE_Y1, REG_CODE_A, REG_CODE_B };
constexpr uint8_t JJ_SOURCE[4] = { REG_CODE_X0, REG_CODE_Y0, REG_CODE_X1, REG_CODE_Y1 };
constexpr int SHIFT_COUNT_SOURCE[8] = { -1, -1, REG_CODE_A1, REG_CODE_B1, REG_CODE_X0, REG_CODE_Y0, REG_CODE_X1, REG_CODE_Y1 };
constexpr uint8_t XY_MODE[4] = { 4, 1, 2, 3 };  // (Rn), (Rn)+Nn, (Rn)-, (Rn)+

// A displacement of `bits` bits, sign-extended.
uint32_t Signed(uint32_t v, int bits) { return v - ((v & (1u << (bits - 1))) << 1); }

Instruction Valid(Instruction i, Kind kind) {
	i.kind = kind;
	return i;
}

// A word that is no instruction. Some formats have taken their second word before finding that out, and the
// interpreter then steps over both.
Instruction Invalid(uint8_t length = 1) {
	Instruction i;
	i.length = length;
	return i;
}

// ---------------------------------------------------------------- parallel instructions

// X:ea or Y:ea with one register, or #xxxxxx to a register (01dd 0/1ddd ...).
Instruction DecodeMemoryMove(const Word & c, Instruction i) {
	int data = c.bits(21, 20) << 3 | c.bits(18, 16);
	if (data < 4) return Invalid();  // the long (L:) moves
	i.data = data;
	if (!c.bit(19) && c.bits(15, 8) == 0xF4) {  // #xxxxxx,D
		i.move = Move::Immediate;
		i.value = c.next;
		i.length = 2;
		return Valid(i, Kind::Parallel);
	}
	i.space = c.bit(19);
	i.read = c.bit(15);
	if (c.bit(14)) {
		i.move = Move::Memory;
		i.mode = c.bits(13, 11);
		i.areg = c.bits(10, 8);
		if (i.mode == 6) {  // an absolute address
			if (i.areg != 0) return Invalid();
			i.value = c.next;
			i.length = 2;
		}
	} else {
		i.move = Move::Absolute;
		i.value = c.bits(13, 8);
	}
	return Valid(i, Kind::Parallel);
}

Instruction DecodeParallel(const Word & c) {
	Instruction i;
	i.alu = c.w & 0xFF;
	uint32_t field = c.w >> 8;  // the sixteen bits of the move
	if (field == 0x2000) return Valid(i, Kind::Parallel);
	if ((field & 0xFFE0) == 0x2040) {
		i.move = Move::AddressUpdate;
		i.mode = c.bits(12, 11);
		i.areg = c.bits(10, 8);
		return Valid(i, Kind::Parallel);
	}
	if ((field & 0xFFE0) == 0x2020) {
		i.move = Move::IfCc;
		i.condition = c.bits(11, 8);
		i.updateFlags = c.bit(12);
		return Valid(i, Kind::Parallel);
	}
	if ((field & 0xFC00) == 0x2000) {
		i.move = Move::Register;
		i.source = c.bits(17, 13);
		i.target = c.bits(12, 8);
		if (i.source < 4 || i.target < 4) return Invalid();
		return Valid(i, Kind::Parallel);
	}
	if ((field & 0xE000) == 0x2000) {  // #xx,D: left-aligned into a fraction register, else right-aligned
		i.move = Move::Immediate;
		i.target = c.bits(20, 16);
		if (i.target < 4) return Invalid();
		bool fraction = (i.target >= REG_CODE_X0 && i.target <= REG_CODE_Y1) || i.target == REG_CODE_A ||
			i.target == REG_CODE_B;
		i.value = fraction ? c.bits(15, 8) << 16 : c.bits(15, 8);
		i.data = i.target;
		return Valid(i, Kind::Parallel);
	}
	if ((field & 0xC000) == 0x4000) return DecodeMemoryMove(c, i);
	if (c.bit(23)) {  // XY
		i.move = Move::XY;
		i.read = c.bit(15);
		i.mode = XY_MODE[c.bits(12, 11)];
		i.areg = c.bits(10, 8);
		i.data = X_DATA[c.bits(19, 18)];
		i.yRead = c.bit(22);
		i.yMode = XY_MODE[c.bits(21, 20)];
		i.yAreg = c.bits(14, 13) | (c.bit(10) ? 0 : 4);
		i.yData = Y_DATA[c.bits(17, 16)];
		return Valid(i, Kind::Parallel);
	}
	return Invalid();
}

// ---------------------------------------------------------------- the others

Instruction AluImmediate(const Word & c, uint32_t value, uint8_t length, bool fraction) {
	Instruction i;
	i.operation = c.bits(2, 0);
	if (i.operation == 1 || i.operation == 7) return Invalid(length);
	i.accumulator = c.bit(3);
	i.value = value;
	i.length = length;
	// the short form is an integer in A1; the long form a whole word
	i.fraction = fraction;
	return Valid(i, Kind::AluImmediate);
}

Instruction MovePeripheral(const Word & c) {
	Instruction i;
	i.space = c.bit(16);
	i.peripheral = c.bits(5, 0);
	i.read = !c.bit(15);              // from the peripheral
	if (c.bits(7, 6) == 0) {
		i.data = c.bits(13, 8);
		return Valid(i, Kind::PeripheralRegister);
	}
	if (!c.bit(7)) return Invalid();
	i.mode = c.bits(13, 11);
	i.areg = c.bits(10, 8);
	if (i.mode == 6 && i.areg == 4 && !i.read) {  // movep #xxxxxx,x:pp
		i.value = c.next;
		i.length = 2;
		return Valid(i, Kind::PeripheralImmediate);
	}
	if (i.mode == 6 && i.areg != 0) return Invalid();
	i.memorySpace = c.bit(6);
	if (i.mode == 6) {
		i.address = c.next;
		i.length = 2;
	}
	return Valid(i, Kind::PeripheralMemory);
}

Instruction Loop(const Word & c) {
	Instruction i;
	int form = c.bits(7, 4);
	if (c.bit(7)) {  // #count
		i.count = c.bits(15, 8) | c.bits(3, 0) << 8;
		if (form == 8 || form == 9) {
			i.relative = form == 9;
			i.value = c.next;
			i.length = 2;
			return Valid(i, Kind::Do);
		}
		return form == 10 ? Valid(i, Kind::Rep) : Invalid();
	}
	if (c.bits(15, 14) == 3 && (c.w & 0xCF) == 0) {  // by a register
		i.countInRegister = true;
		i.source = c.bits(13, 8);
		int t = c.bits(5, 4);
		if (t == 0 || t == 1) {
			i.relative = t == 1;
			i.value = c.next;
			i.length = 2;
			return Valid(i, Kind::Do);
		}
		if (t == 2) return Valid(i, Kind::Rep);
	}
	return Invalid();
}

Instruction AbsoluteJump(uint8_t condition, bool subroutine, uint32_t target, uint8_t length) {
	Instruction i;
	i.condition = condition;
	i.subroutine = subroutine;
	i.value = target & 0xFFFFFF;
	i.length = length;
	return Valid(i, Kind::Jump);
}

Instruction ShortBranch(const Word & c) {  // bra, bsr, bcc, bscc with a nine-bit displacement
	int displacement = Signed(c.bits(9, 6) << 5 | c.bits(4, 0), 9);
	int select = c.bits(11, 10), cc = c.bits(15, 12);
	Instruction i;
	i.value = (c.at + displacement) & 0xFFFFFF;
	if (select == 3 && cc == 0) {
		i.condition = CONDITION_ALWAYS;
	} else if (select == 2 && cc == 0) {
		i.condition = CONDITION_ALWAYS;
		i.subroutine = true;
	} else if (select == 1) {
		i.condition = cc;
	} else if (select == 0) {
		i.condition = cc;
		i.subroutine = true;
	} else {
		return Invalid();
	}
	return Valid(i, Kind::Branch);
}

Instruction BranchOnBit(const Word & c) {  // brclr, brset
	Instruction i;
	i.bit = c.bits(4, 0);
	i.wantSet = c.bit(5);
	i.length = 2;
	i.value = c.relative();
	i.space = c.bit(6);
	if (c.bits(15, 14) == 3 && c.bits(7, 6) == 2) {
		i.where = BitSource::Register;
		i.data = c.bits(13, 8);
	} else if (c.bits(15, 14) == 3 && !c.bit(7)) {
		i.where = BitSource::Peripheral;
		i.data = c.bits(13, 8);
	} else if (c.bits(15, 14) == 2 && !c.bit(7)) {
		i.where = BitSource::Effective;
		i.mode = c.bits(13, 11);
		i.areg = c.bits(10, 8);
		if (i.mode == 6) return Invalid(2);
	} else if (c.bits(15, 14) == 2) {
		i.where = BitSource::Absolute;
		i.data = c.bits(13, 8);
	} else {
		return Invalid(2);
	}
	return Valid(i, Kind::BranchOnBit);
}

Instruction BitInstruction(const Word & c) {  // bclr, bset, bchg, btst and jclr, jset, jsclr, jsset
	Instruction i;
	bool group = c.bit(16);
	int form = c.bits(15, 14);
	i.bit = c.bits(4, 0);
	if (form == 3) {
		i.where = BitSource::Register;
		i.data = c.bits(13, 8);
		if (c.bit(7)) return Invalid();
		int kind = c.bits(6, 5);
		if (kind >= 2) {
			i.operation = group ? (kind == 2 ? 2 : 3) : (kind == 2 ? 0 : 1);
			return Valid(i, Kind::BitOperation);
		}
		i.wantSet = kind & 1;
		i.subroutine = group;
		i.value = c.next;
		i.length = 2;
		return Valid(i, Kind::JumpOnBit);
	}
	i.space = c.bit(6);
	if (form == 0) {
		i.where = BitSource::Absolute;
		i.data = c.bits(13, 8);
	} else if (form == 2) {
		i.where = BitSource::Peripheral;
		i.data = c.bits(13, 8);
	} else {
		i.where = BitSource::Effective;
		i.mode = c.bits(13, 11);
		i.areg = c.bits(10, 8);
		if (i.mode == 6) return Invalid();
	}
	if (c.bit(7)) {
		i.wantSet = c.bit(5);
		i.subroutine = group;
		i.value = c.next;
		i.length = 2;
		return Valid(i, Kind::JumpOnBit);
	}
	i.operation = group ? (c.bit(5) ? 3 : 2) : (c.bit(5) ? 1 : 0);
	return Valid(i, Kind::BitOperation);
}

Instruction Displaced(uint32_t displacement, int areg, int data, bool space, bool read, uint8_t length) {
	if (data < 4) return Invalid(length);
	Instruction i;
	i.value = displacement;
	i.areg = areg;
	i.data = data;
	i.space = space;
	i.read = read;
	i.length = length;
	return Valid(i, Kind::MoveDisplacement);
}

Instruction DecodeNonParallel(const Word & c) {
	Instruction i;
	uint32_t w = c.w;
	if (w == 0) return Valid(i, Kind::Nop);
	if (w == 0x00000C) return Valid(i, Kind::Rts);
	if (c.is(0xFFFFFC, 0x000008)) {  // inc, dec
		i.accumulator = c.bit(0);
		i.negate = c.bit(1);
		return Valid(i, Kind::IncDec);
	}
	if (w == 0x00008C) return Valid(i, Kind::EndDo);
	if (c.is(0xFF0000, 0) && (c.bits(7, 2) == 0b101110 || c.bits(7, 2) == 0b111110)) {
		i.value = c.bits(15, 8);
		i.operation = c.bits(1, 0);  // mr, ccr, com, eom
		i.wantSet = c.bit(6);        // ori
		return Valid(i, Kind::AndOr);
	}
	if (c.is(0xFFC0F0, 0x014080)) return AluImmediate(c, c.bits(13, 8), 1, false);
	if (c.is(0xFFFFF0, 0x0140C0)) return AluImmediate(c, c.next, 2, true);
	if (c.is(0xFFFFC3, 0x0141C0)) {  // mpyi
		i.source = JJ_SOURCE[c.bits(5, 4)];
		i.accumulator = c.bit(3);
		i.negate = c.bit(2);
		i.value = c.next;
		i.length = 2;
		return Valid(i, Kind::MultiplyImmediate);
	}
	if ((w >> 14) == 0b0000010000) {  // lua (Rn+aa),D
		i.value = Signed(c.bits(13, 11) << 4 | c.bits(7, 4), 7);
		i.areg = c.bits(10, 8);
		i.target = (c.bit(3) ? REG_CODE_N0 : REG_CODE_R0) | c.bits(2, 0);
		return Valid(i, Kind::LuaDisplacement);
	}
	if (c.is(0xFFE0E0, 0x044000)) {  // lua ea,D
		i.mode = c.bits(12, 11);
		i.areg = c.bits(10, 8);
		int d = c.bits(4, 0);
		if (!(d >> 4)) return Invalid();
		i.target = (d & 8 ? REG_CODE_N0 : REG_CODE_R0) | (d & 7);
		return Valid(i, Kind::LuaUpdate);
	}
	if (c.is(0xFF00E0, 0x0500A0)) {  // movec #xx,control
		i.value = c.bits(15, 8);
		i.target = 0x20 | c.bits(4, 0);
		return Valid(i, Kind::ImmediateToControl);
	}
	if (c.is(0xFFFFE0, 0x05F420)) {  // movec #xxxxxx,control
		i.value = c.next;
		i.length = 2;
		i.target = 0x20 | c.bits(4, 0);
		return Valid(i, Kind::ImmediateToControl);
	}
	if (c.is(0xFFC0E0, 0x04C0A0)) {  // movec S,control
		i.source = c.bits(13, 8);
		i.target = 0x20 | c.bits(4, 0);
		return Valid(i, Kind::RegisterToRegister);
	}
	if (c.is(0xFFC0E0, 0x0440A0)) {  // movec control,D
		i.source = 0x20 | c.bits(4, 0);
		i.target = c.bits(13, 8);
		return Valid(i, Kind::RegisterToRegister);
	}
	if (c.is(0xFE0000, 0x080000) && c.bit(14)) return MovePeripheral(c);
	if (c.is(0xFFFFF0, 0x0C1FF0)) {  // cmpu
		i.operation = c.bits(3, 1);
		i.accumulator = c.bit(0);
		return Valid(i, Kind::Cmpu);
	}
	if (c.is(0xFFFE00, 0x0C1C00)) {  // asr/asl #n,S,D
		i.count = c.bits(6, 1);
		i.accumulator = c.bit(7);
		i.otherAccumulator = c.bit(0);
		i.left = c.bit(8);
		return Valid(i, Kind::ShiftImmediate);
	}
	if (c.is(0xFFFFC0, 0x0C1E40)) {  // asl/asr sss,S,D
		int source = SHIFT_COUNT_SOURCE[c.bits(3, 1)];
		if (source < 0) return Invalid();
		i.source = source;
		i.accumulator = c.bit(4);
		i.otherAccumulator = c.bit(0);
		i.left = !c.bit(5);
		return Valid(i, Kind::ShiftRegister);
	}
	if (c.is(0xFFFF80, 0x0C1E80)) {  // lsl/lsr #n,D
		i.count = c.bits(5, 1);
		i.accumulator = c.bit(0);
		i.left = !c.bit(6);
		return Valid(i, Kind::LogicalShiftImmediate);
	}
	if ((w >> 16) == 0x06) return Loop(c);
	if (c.is(0xFFF000, 0x0C0000)) return AbsoluteJump(CONDITION_ALWAYS, false, c.bits(11, 0), 1);
	if (c.is(0xFFF000, 0x0D0000)) return AbsoluteJump(CONDITION_ALWAYS, true, c.bits(11, 0), 1);
	if (c.is(0xFF0000, 0x0E0000)) return AbsoluteJump(c.bits(15, 12), false, c.bits(11, 0), 1);
	if (c.is(0xFF0000, 0x0F0000)) return AbsoluteJump(c.bits(15, 12), true, c.bits(11, 0), 1);
	if (w == 0x0AF080) return AbsoluteJump(CONDITION_ALWAYS, false, c.next, 2);
	if (w == 0x0BF080) return AbsoluteJump(CONDITION_ALWAYS, true, c.next, 2);
	if (c.is(0xFFFFF0, 0x0AF0A0)) return AbsoluteJump(c.bits(3, 0), false, c.next, 2);
	if (c.is(0xFFFFF0, 0x0BF0A0)) return AbsoluteJump(c.bits(3, 0), true, c.next, 2);
	if (c.is(0xFEC0FF, 0x0AC080) || c.is(0xFEC0F0, 0x0AC0A0)) {  // jmp/jsr/jcc/jscc ea
		i.mode = c.bits(13, 11);
		i.areg = c.bits(10, 8);
		if (i.mode == 6) return Invalid();
		i.condition = c.bit(5) ? c.bits(3, 0) : CONDITION_ALWAYS;
		i.subroutine = c.bit(16);
		return Valid(i, Kind::JumpIndirect);
	}
	if (c.is(0xFF0020, 0x050000)) return ShortBranch(c);
	if (w == 0x0D10C0 || w == 0x0D1080 || c.is(0xFFFFF0, 0x0D1040) || c.is(0xFFFFF0, 0x0D1000)) {
		i.length = 2;
		i.value = c.relative();
		if (w == 0x0D10C0) {
			i.condition = CONDITION_ALWAYS;
		} else if (w == 0x0D1080) {
			i.condition = CONDITION_ALWAYS;
			i.subroutine = true;
		} else {
			i.condition = c.bits(3, 0);
			i.subroutine = !c.bit(6);
		}
		return Valid(i, Kind::Branch);
	}
	if ((w >> 16) == 0x0C && c.bits(15, 14) >= 2) return BranchOnBit(c);
	if (c.is(0xFF0000, 0x020000) || c.is(0xFF0000, 0x030000)) {  // move x:(Rn+aa), seven-bit displacement
		if (!c.bit(7)) return Invalid();
		uint32_t displacement = Signed(c.bits(16, 11) << 1 | c.bits(6, 6), 7);
		return Displaced(displacement, c.bits(10, 8), c.bits(3, 0), c.bit(5), c.bit(4), 1);
	}
	if (c.is(0xFEF880, 0x0A7080))  // move x:(Rn+xxxx)
		return Displaced(c.next, c.bits(10, 8), c.bits(5, 0), c.bit(16), c.bit(6), 2);
	if (c.is(0xFE0000, 0x0A0000)) return BitInstruction(c);
	return Invalid();
}

}  // namespace

Instruction Decode(uint32_t w, uint32_t next, uint32_t at) {
	Word c{ w, next, at };
	bool parallel = (w >> 20) != 0 || ((w >> 17) == 0b0000100 && !(w & 0x4000));
	return parallel ? DecodeParallel(c) : DecodeNonParallel(c);
}

}  // namespace jet2audio
