// A vertex program cut down to what its position needs, and decoded once.
//
// To place a small draw on a wide screen, host/device.cpp's PlaceOf runs the draw's NV2A vertex program on the CPU
// for its vertices and looks at the positions. host/shaders.cpp's RunVertexProgram does that run: it takes every
// instruction's fields out of its words again for every vertex, and runs the whole program, most of which makes
// colours, fog and texture coordinates that the run throws away. In the title's flyover that was 0.83 ms a frame of
// the device thread (CPU capture m30j-cpu: jet2.out/opt/device-results-2026-12-22.md).
//
// A PositionProgram is built once from a program's words, when the game creates the shader. It holds only the
// instructions that can change the position register, with their fields taken apart, and run() leaves in that
// register exactly what RunVertexProgram leaves: the same operations on the same values in the same order.
// tests/device_cost/reference/compare_with_jet2.cpp runs both on programs made by chance.
#pragma once

#include <stdint.h>

#include <vector>

namespace jet2::device {

class PositionProgram {
public:
    // kEverything keeps every instruction that writes a register of the CPU run; the tests compare it with the cut.
    enum class Keep { kPosition, kEverything };

    // words: four an instruction, as the game gave them to CreateVertexShader after the header word. A program ends
    // at its first instruction marked last, or after `instructions` of them.
    void build(const uint32_t * words, uint32_t instructions, Keep keep = Keep::kPosition);

    // One vertex. v: the 16 input registers; c: the 192 constant registers; pos: the position register (r12) as the
    // program leaves it.
    void run(const float v[16][4], const float c[192][4], float pos[4]) const;

    uint32_t steps() const { return static_cast<uint32_t>(steps_.size()); }

    // The decoded form, public for the helpers in position_program.cpp that build and run it.
    enum Source : uint8_t { kZero, kTemp, kInput, kConstant };

    struct Operand {
        Source source = kZero;
        uint8_t index = 0;        // the register: r0-r12, v0-v15 or c0-c255 (before a0 is added)
        bool relative = false;    // a constant's number has a0 added
        bool negate = false;
        uint8_t lane[4] = {};     // the component each lane reads
    };

    // One instruction that is kept. A half whose results nothing needs is 0 and is not run.
    struct Step {
        Operand a, b, c;
        uint8_t reads = 0;            // the operands the halves that run take (kReadsA, B, C in the .cpp)
        uint8_t mac = 0;              // the multiply half's operation, 1-12
        uint8_t ilu = 0;              // the other half's operation, 1-7
        bool sets_address = false;    // a0 = floor(A.x + 0.001)
        uint8_t temp = 0;             // the multiply half's result goes to the lanes temp_mask of r[temp],
        uint8_t temp_mask = 0;
        uint8_t ilu_temp = 0;         // the other half's to the lanes ilu_mask of r[ilu_temp],
        uint8_t ilu_mask = 0;
        uint8_t out_mask = 0;         // and one of the two to the lanes out_mask of r12, the position
        bool out_from_ilu = false;
    };

    // The kept instructions, in order, for affine_run.h.
    const std::vector<Step> & step_list() const { return steps_; }
    // True when the program writes the position in a way run() leaves out and the GPU does not: a load of a0 that
    // also names the position output (host/shaders.cpp ProgramBody writes A there). affine_run refuses it.
    bool gpu_writes_more() const { return gpu_writes_more_; }

private:
    std::vector<Step> steps_;
    bool gpu_writes_more_ = false;
};

}  // namespace jet2::device
