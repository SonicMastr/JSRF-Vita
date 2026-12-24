// The part of a vertex program that makes its position, run once for a draw instead of once for a vertex: with the
// constants known and the position input left as a variable, the position before the screen-space end is a linear
// (affine) function of that input, one row of five numbers for each lane. view_cull.h uses it to prove that a box of
// vertices lies wholly outside the picture (task M30o-V).
//
// What a lane can be, at any point of the program:
//   a number    the same for every vertex of the draw; computed exactly as PositionProgram::run computes it
//   affine      k[0]*x + k[1]*y + k[2]*z + k[3]*w + k[4] of the position input's x, y, z, w
//   unknown     anything else (a product of two affine lanes, a reciprocal of one, an input that changes from vertex
//               to vertex and is not the position, a relative read through an address that is not a number)
// Unknown spreads: a result that uses an unknown lane is unknown. The run stops before the program's last two steps,
// the XDK's screen-space end, which view_cull.cpp applies itself; a program that ends another way is refused.
//
// The operations (PositionProgram's numbers; NV2A, as position_program.cpp's run() and host/shaders.cpp's
// ProgramBody write them), and what each does to affine lanes and number lanes. "number op" means run()'s own float
// operation on two numbers. An infinity or a NaN goes on only through copies and sums: any other operation on one is
// unknown, since the GPU's MUL makes 0 * infinity 0 (host/shaders.cpp Mul) where run() makes NaN, and MIN, MAX or a
// compare can then turn the NaN into an ordinary number.
//   multiply half
//     1  MOV      A                        keeps what A is
//     2  MUL      A*B                      number op; affine*number stays affine; affine*affine is unknown
//     3  ADD      A+C                      number op; with an affine side it stays affine (affine+affine too)
//     4  MAD      A*B+C                    MUL, then ADD
//     5  DP3      dot(A.xyz, B.xyz)        as a sum of MULs
//     6  DPH      dot(A.xyz, B.xyz)+B.w    as a sum of MULs plus B.w
//     7  DP4      dot(A, B)                as a sum of MULs
//     8  DST      (1, A.y*B.y, A.z, B.w)   x is the number 1; y as MUL; z and w as MOV
//     9  MIN, 10 MAX, 11 SLT, 12 SGE       number op; unknown if either side is affine
//     13 load a0  (int)floor(A.x+0.001)    A.x a number: a0 is known; else every read through a0 is unknown
//   other half, of C
//     1  MOV      C                        keeps what C is
//     2  RCP, 3 RCC                        number op (RCC: unknown where the GPU's clamp differs from RCP);
//                                          unknown of an affine lane
//     4  RSQ, 5 EXP, 6 LOG, 7 LIT          number op; unknown of an affine lane
// Beside the number op, each lane carries m, the sum of the magnitudes of every term that made it: it bounds how far
// the GPU's float arithmetic can be from the exact row (view_cull.cpp). A lane that used a variable stays affine even
// where its coefficients cancel to 0, so a number is always computed from numbers alone.
#pragma once

#include <stdint.h>

#include "position_program.h"

namespace jet2::device {

// One lane of a row: value = k[0]*x + k[1]*y + k[2]*z + k[3]*w + k[4] of the position input. m: the same sum over
// the magnitudes of the terms (m[j] >= |k[j]|), which bounds the rounding error of computing it in floats.
struct AffineLane {
    float k[5];
    float m[5];
};

// What an input register is to the run, for one draw. A register the draw's attributes supply holds its numbers in
// `attribute_values` (four floats each, in register order), and only the lanes set in `same` are the same at every
// vertex; any other register holds `other`'s four floats for the whole draw. Read only for a register the program
// reads.
struct AffineInputs {
    int position = 0;                        // the v register whose lanes are the variables x, y, z, w
    uint16_t attributes = 0;
    uint64_t same = 0;                       // bit 4k + l: lane l of attribute register k does not change
    const float * attribute_values = nullptr;
    const float (*other)[4] = nullptr;       // v0..v15
};

enum class AffineFailure : uint8_t {
    kNone,          // the rows are there
    kEnd,           // the program does not end with the screen-space end this can undo
    kOtherInput,    // a row depends on an input that changes from vertex to vertex and is not the position
    kUnknownLane,   // a row depends on an operation that is not linear (or one the CPU and the GPU do differently)
};

// The position register before the screen-space end.
struct AffineResult {
    AffineFailure failure = AffineFailure::kEnd;
    AffineLane x, y, w;
};

// True when the last two steps are the XDK compiler's screen-space end:
//   mul r12.xyz, r12, c58   and, in the same instruction, rcc r1.x, r12.w
//   mad r12.xyz, r12, r1.x, c59
bool ends_with_screen_space(const PositionProgram & program);

// The rows of r12's x, y and w before the screen-space end, for constants c (192 registers) with c58 and c59 replaced
// by row58 and row59 (what host/device.cpp's Prepare gives the GPU).
AffineResult affine_run(const PositionProgram & program, const AffineInputs & inputs, const float (*c)[4],
                        const float row58[4], const float row59[4]);

}  // namespace jet2::device
