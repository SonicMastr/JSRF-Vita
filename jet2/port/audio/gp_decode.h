// What an instruction word of the DSP56300 means: the decoder's output, before a handler is chosen for it. The
// encodings are those of the DSP56300 Family Manual (appendix A), as far as the effects image's programs use them;
// any other word is Kind::Bad. jet2/port/tests/audio compares this, word by word over all 2^24, with the interpreter.
#pragma once
#include <stdint.h>

namespace jet2audio {

// The six-bit register codes of the instructions, which index Registers::r. Codes 8..15 are the accumulators' parts
// and are held in Registers::acc instead.
enum : int {
	REG_CODE_X0 = 4, REG_CODE_X1, REG_CODE_Y0, REG_CODE_Y1,
	REG_CODE_A0 = 8, REG_CODE_B0, REG_CODE_A2, REG_CODE_B2, REG_CODE_A1, REG_CODE_B1, REG_CODE_A, REG_CODE_B,
	REG_CODE_R0 = 0x10, REG_CODE_N0 = 0x18, REG_CODE_M0 = 0x20,
	REG_CODE_EP = 0x2A, REG_CODE_VBA = 0x30, REG_CODE_SC = 0x31, REG_CODE_SZ = 0x38, REG_CODE_SR = 0x39,
	REG_CODE_OMR = 0x3A, REG_CODE_SP = 0x3B, REG_CODE_SSH = 0x3C, REG_CODE_SSL = 0x3D, REG_CODE_LA = 0x3E,
	REG_CODE_LC = 0x3F,
};

enum class Kind : uint8_t {
	Bad,
	Parallel,         // a data ALU operation with a parallel move
	Nop, Rts, IncDec, EndDo,
	AndOr,            // andi / ori on mr, ccr, com or eom
	AluImmediate,     // add, sub, cmp, and, or, eor with an immediate
	MultiplyImmediate,
	LuaDisplacement,  // lua (Rn+aa),D
	LuaUpdate,        // lua (Rn)+Nn etc.,D
	ImmediateToControl,
	RegisterToRegister,
	PeripheralImmediate, PeripheralRegister, PeripheralMemory,  // movep
	Cmpu,
	ShiftImmediate, ShiftRegister,       // asr / asl
	LogicalShiftImmediate,               // lsl / lsr
	Do, Rep,
	Jump,                                // jmp, jsr, jcc, jscc to an absolute address
	JumpIndirect,                        // the same to an effective address
	Branch,                              // bra, bsr, bcc, bscc (the target is absolute here)
	BranchOnBit, JumpOnBit, BitOperation,
	MoveDisplacement,                    // move x:(Rn+disp) to or from a register
};

enum class Move : uint8_t {
	None,
	IfCc,           // the ALU operation only when the condition holds
	AddressUpdate,  // (Rn)+ and the like, no transfer
	Register,       // register to register
	Immediate,      // #value to a register
	Memory,         // one X or Y word, by an effective address
	Absolute,       // one X or Y word at a six-bit address
	XY,             // an X and a Y word together
};

enum class BitSource : uint8_t { Register, Peripheral, Effective, Absolute };

struct Instruction {
	Kind kind = Kind::Bad;
	uint8_t length = 1;
	Move move = Move::None;
	uint8_t alu = 0;            // a parallel instruction's low byte
	uint32_t value = 0;         // immediate, branch target, displacement or loop end
	// the X operand of a parallel move, or the only one
	bool space = false;         // Y rather than X memory (or the peripheral's space)
	bool read = false;          // memory to register
	uint8_t mode = 0, areg = 0;  // addressing mode and address register
	uint8_t data = 0;           // register code of the data
	// the Y operand of an XY move
	bool yRead = false;
	uint8_t yMode = 0, yAreg = 0, yData = 0;
	// others
	uint8_t source = 0, target = 0;  // register codes
	uint8_t condition = 0;       // Jcc's and IFcc's code; 16 = always
	bool updateFlags = false;    // IFcc.U
	bool subroutine = false;     // jsr, bsr
	bool negate = false;         // mpyi with a negated product, dec rather than inc
	bool accumulator = false;    // B rather than A
	bool otherAccumulator = false;  // the destination of a shift
	uint8_t operation = 0;       // an immediate ALU operation, andi's target, a bit operation
	uint8_t bit = 0;
	BitSource where = BitSource::Register;
	bool wantSet = false;        // jset / brset rather than jclr / brclr
	bool left = false;           // a shift's direction
	bool fraction = false;       // an immediate that is a whole word, not an integer in A1
	// movep
	uint8_t peripheral = 0;      // the peripheral's address is $FFFFC0 + peripheral
	bool memorySpace = false;    // the space of the memory operand
	uint32_t address = 0;        // its absolute address (mode 6)
	bool countInRegister = false;  // do / rep by a register
	uint32_t count = 0;          // do / rep by an immediate
	bool relative = false;       // dor
};

constexpr uint8_t CONDITION_ALWAYS = 16;

// The instruction in word w (at address at), with the word after it.
Instruction Decode(uint32_t w, uint32_t next, uint32_t at);

}  // namespace jet2audio
