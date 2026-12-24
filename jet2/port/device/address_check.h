// A measurement for the GXM renderer's constant blocks (the M29 audit note, section 3, item 2): do the game's NV2A
// vertex programs ever read a constant below c[96] through the relative address register a0? A vertex block carries
// c0-c57 and c60-c95, which the programs can reach only that way, with a negative a0.
//
// On only with JET2_CHECK_ADDRESS=1 and the null renderer (hooks.cpp). Then no geometry is kept, every vertex of a
// draw whose program reads a constant through a0 is run on the CPU (host/device.cpp CheckAddressRegister), and
// host/shaders.cpp RunVertexProgram reports each such read here. All on the device layer's thread.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

namespace jet2::device {

// True when an instruction of the program (four words each) reads a constant through a0: bit 1 of the fourth word, as
// RunVertexProgram reads it. Bit 0 of that word marks the last instruction.
inline bool reads_through_address(const uint32_t * program, size_t instructions) {
    for (size_t n = 0; n < instructions; n++) {
        const uint32_t word = program[4 * n + 3];
        if (word & 2) return true;
        if (word & 1) break;
    }
    return false;
}

class AddressCheck {
public:
    bool on = false;

    // One relative read: the value of a0 and the register it named. c58 and c59 are copied into a block in any case.
    // Never inlined: inlined at RunVertexProgram's three operand reads, it made the interpreter spill its own values
    // to keep these fields in registers, with the check off too.
    __attribute__((noinline)) void read(int a0, int index) {
        if (a0 < draw_a0_) draw_a0_ = a0;
        if (index != 58 && index != 59 && index < draw_index_) draw_index_ = index;
    }
    void begin_draw() { draw_a0_ = draw_index_ = NONE; }
    void end_draw(uint32_t vertices) {
        draws_++;
        vertices_ += vertices;
        negative_ += draw_a0_ < 0;
        below_ += draw_index_ < FIRST_PROGRAM_CONSTANT;
        if (draw_a0_ < lowest_) lowest_ = draw_a0_;
    }
    // The totals since the start, once a second; false between.
    bool line(uint64_t now_us, char * out, size_t size) {
        if (now_us - since_us_ < 1000000) return false;
        since_us_ = now_us;
        snprintf(out, size,
                 "address register: %u draws (%llu vertices) read constants through a0, %u with a0 < 0, %u below c96; "
                 "lowest a0 %d",
                 draws_, static_cast<unsigned long long>(vertices_), negative_, below_, lowest_ == NONE ? 0 : lowest_);
        return true;
    }

private:
    static constexpr int NONE = 1 << 30;   // no relative read yet
    static constexpr int FIRST_PROGRAM_CONSTANT = 96;
    int draw_a0_ = NONE;
    int draw_index_ = NONE;
    int lowest_ = NONE;
    uint32_t draws_ = 0, negative_ = 0, below_ = 0;
    uint64_t vertices_ = 0;
    uint64_t since_us_ = 0;
};

inline AddressCheck address_check;

}  // namespace jet2::device
