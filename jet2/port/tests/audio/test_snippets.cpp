// Hand-assembled DSP56300 snippets with results worked out by hand. The words were checked with a disassembler; the
// mnemonic is beside each. These need neither the Jet2 clone nor the disc.
#include <initializer_list>

#include <doctest.h>

#include "gp_engine.h"

using jet2audio::GpEngine;
using namespace jet2audio;

namespace {

constexpr uint32_t BASE = 0x100;
constexpr uint32_t RTS = 0x00000C;

struct Program {
	GpEngine gp;
	uint32_t at = BASE;
	Program & add(std::initializer_list<uint32_t> words) {
		for (uint32_t w : words) gp.p[at++] = w;
		return *this;
	}
	bool run() {
		gp.p[at] = RTS;
		gp.CodeChanged();
		return gp.Call(BASE, 100000);
	}
	uint32_t x0() const { return gp.reg.r[REG_CODE_X0]; }
	uint32_t r(int i) const { return gp.reg.r[REG_CODE_R0 + i]; }
	bool flag(uint32_t bit) {
		gp.Sync();
		return gp.reg.r[REG_CODE_SR] & bit;
	}
};

}  // namespace

TEST_CASE("a fractional multiply-accumulate of halves") {
	Program p;
	p.add({ 0x244000 });          // move #$400000,x0 (0.5)
	p.add({ 0x264000 });          // move #$400000,y0
	p.add({ 0x200013 });          // clr a
	p.add({ 0x2000D2 });          // mac y0,x0,a
	p.add({ 0x565800 });          // move a,x:(r0)+
	REQUIRE(p.run());
	CHECK(p.gp.x[0] == 0x200000);  // 0.25
	CHECK(p.r(0) == 1);
}

TEST_CASE("moving a full accumulator saturates and sets the sticky limit bit") {
	Program p;
	p.add({ 0x44F400, 0x7FFFFF });  // move #$7FFFFF,x0
	p.add({ 0x200041 });            // tfr x0,a
	p.add({ 0x200040 });            // add x0,a
	p.add({ 0x566000 });            // move a,x:(r0)
	REQUIRE(p.run());
	CHECK(p.gp.x[0] == 0x7FFFFF);
	CHECK(p.flag(SR_L));
	CHECK(p.gp.reg.acc[0] == (int64_t)0xFFFFFE000000LL);  // the accumulator keeps the true sum
}

TEST_CASE("macr rounds a tie to even") {
	Program p;
	// a = 1 * 0x800000 (-1.0) fractional is -2^-23: A1 = $FFFFFF, A0 = 0; no tie. A tie: x0 = 1, y0 = $400000
	// gives 2^-24 exactly: A = 0:000000:800000, which convergent rounding takes to even (zero).
	p.add({ 0x44F400, 0x000001 });  // move #>$1,x0
	p.add({ 0x264000 });            // move #$400000,y0
	p.add({ 0x200013 });            // clr a
	p.add({ 0x2000D3 });            // macr y0,x0,a
	REQUIRE(p.run());
	CHECK(p.gp.reg.acc[0] == 0);
	Program q;
	q.add({ 0x44F400, 0x000003 });  // move #>$3,x0  (3 * 2^-24 = 1.5 * 2^-23, a tie between 1 and 2)
	q.add({ 0x264000 });
	q.add({ 0x200013 });
	q.add({ 0x2000D3 });
	REQUIRE(q.run());
	CHECK(q.gp.reg.acc[0] == (int64_t)2 << 24);
}

TEST_CASE("modulo addressing walks a ring") {
	Program p;
	p.add({ 0x05F420 | 0, 0x000003 });  // movec #$3,m0 (the long form)
	p.add({ 0x60F400, 0x000010 });  // move #>$10,r0
	p.add({ 0x060680, 0x000000 });  // placeholder, replaced below
	p.at -= 2;
	p.add({ 0x0606A0 });            // rep #6
	p.add({ 0x44D800 });            // move x:(r0)+,x0
	for (uint32_t i = 0; i < 4; i++) p.gp.x[0x10 + i] = 100 + i;
	REQUIRE(p.run());
	CHECK(p.r(0) == 0x12);          // 6 steps around a ring of 4
	CHECK(p.x0() == 101);
}

TEST_CASE("a DO loop adds a vector into another") {
	Program p;
	p.add({ 0x60F400, 0x000010 });  // move #>$10,r0
	p.add({ 0x61F400, 0x000100 });  // move #>$100,r1
	p.add({ 0x060490, 0x000000 });  // dor #4,(end)
	uint32_t loopEnd = p.at + 4;
	p.gp.p[p.at - 1] = loopEnd - (p.at - 2) - 1;  // the last word's displacement from the DOR
	p.add({ 0x44D800, 0x56E100, 0x200040, 0x565900 });  // x:(r0)+,x0 / x:(r1),a / add x0,a / a,x:(r1)+
	for (uint32_t i = 0; i < 4; i++) {
		p.gp.x[0x10 + i] = i * 0x10;
		p.gp.x[0x100 + i] = 0x1000;
	}
	p.gp.x[0x103] = 0x7FFFFF;
	REQUIRE(p.run());
	CHECK(p.gp.x[0x100] == 0x1000);
	CHECK(p.gp.x[0x102] == 0x1020);
	CHECK(p.gp.x[0x103] == 0x7FFFFF);  // 0x7FFFFF + 0x30 saturates
	CHECK(p.r(0) == 0x14);
	CHECK(p.r(1) == 0x104);
	CHECK(p.flag(SR_L));
	CHECK(p.gp.reg.r[REG_CODE_SP] == 0);
}

TEST_CASE("nested loops and subroutines return where they should") {
	Program p;
	p.add({ 0x200013 });            // clr a
	p.add({ 0x060380, 0x000000 });  // do #3,(end)
	uint32_t outer = p.at - 1;
	p.add({ 0x060380, 0x000000 });  // do #3,(end)
	uint32_t inner = p.at - 1;
	p.add({ 0x014180 });            // add #$1,a
	p.gp.p[inner] = p.at - 1;       // LA: the loop's last word
	p.add({ 0x000000 });            // nop
	p.gp.p[outer] = p.at - 1;
	p.add({ 0x0D0120 });            // jsr $120
	p.add({ 0x565800 });            // move a,x:(r0)+
	p.gp.p[0x120] = 0x014180;       // add #$1,a
	p.gp.p[0x121] = RTS;
	REQUIRE(p.run());
	CHECK(p.gp.x[0] == 10);
}

TEST_CASE("condition codes drive the branches") {
	Program p;
	p.add({ 0x56F400, 0x000200 });  // move #>$200,a
	p.add({ 0x44F400, 0x000300 });  // move #>$300,x0
	p.add({ 0x200045 });            // cmp x0,a      (a - x0 < 0)
	p.add({ 0x0D1041, 0x000003 });  // bge *+3       (not taken)
	p.add({ 0x565800 });            // move a,x:(r0)+
	p.add({ 0x0D1049, 0x000003 });  // blt *+3       (taken)
	p.add({ 0x565800 });            // move a,x:(r0)+  (skipped)
	REQUIRE(p.run());
	CHECK(p.r(0) == 1);
	CHECK(p.gp.x[0] == 0x200);
	CHECK(p.flag(SR_N));
}

TEST_CASE("the DMA engine copies to the scratch memory and back") {
	Program p;
	GpEngine & gp = p.gp;
	gp.scratch.assign(0x1000, 0);
	// two nodes of seven words at x:$200: X $300.. to scratch $40, then scratch $40.. to Y $20
	const uint32_t nodes[14] = {
		0x207, 2 | 15 << 5 | 2 << 10, 4, 0x300, 0x40, 0, 0xFFF,
		0x4000, 0 | 15 << 5 | 2 << 10, 4, 0x1800 + 0x20, 0x40, 0, 0xFFF,
	};
	for (int i = 0; i < 14; i++) gp.x[0x200 + i] = nodes[i];
	for (int i = 0; i < 4; i++) gp.x[0x300 + i] = 0x123400 + i;
	p.add({ 0x08F484 | 0x10, 0x000200 });  // movep #$200,x:$FFFFD4 (next node)
	p.add({ 0x08F496, 0x000001 });          // movep #$1,x:$FFFFD6 (start)
	REQUIRE(p.run());
	for (int i = 0; i < 4; i++) CHECK(gp.y[0x20 + i] == 0x123400u + i);
	CHECK(gp.interrupts == 0x80);
	CHECK(gp.dmaWords == 8);
}

TEST_CASE("running past the budget stops the call") {
	Program p;
	p.add({ 0x0C0100 });  // jmp $100
	p.gp.p[0x101] = RTS;
	p.gp.CodeChanged();
	CHECK_FALSE(p.gp.Call(BASE, 100));
}

TEST_CASE("an unknown instruction stops the call") {
	Program p;
	p.add({ 0x000087 });  // not an instruction
	CHECK_FALSE(p.run());
}
