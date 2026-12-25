// How a vertex program makes its position, read once from the HLSL it is made from (Jet2 host/shaders.cpp), for the
// runs of a kept mesh (runs.h): only where the clip position's x, y and w are a linear function of the position
// attribute, ATTR0, and of nothing else of the vertex. Two forms are known; a program of any other form has none, and
// its draws are drawn whole.
//
// - The fixed function pipeline that transforms: the position is ATTR0's x, y, z (w 1) through worldViewProjection, then
//   the guest viewport and the widescreen scale, all linear.
// - An NV2A vertex program that ends with the console's own viewport step (mul r12, c[58]; rcc r1.x, r12.w;
//   mad r12, r12, r1.x, c[59]) and makes r12's x, y and w before it by moves, products, sums and dot products of ATTR0,
//   constants and numbers made so, where no product is of two numbers that both depend on the vertex. The 1/w of the
//   step and the w of the program's end cancel: the clip position is linear again.
//
// The names and the text of both come from shaders.cpp; a program that says anything else has no form, so a change there
// can only turn the runs off.
#pragma once

#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

#include "runs.h"
#include "source_text.h"

namespace jet2::gxm {

// One operand of a program's instruction.
struct LinearOperand {
    enum class From : uint8_t { kZero, kTemp, kPosition, kDefault, kConstant, kOther };
    From from = From::kZero;
    uint8_t index = 0;        // the temporary r0-r12, the default 0-15 or the constant c 0-191
    bool negate = false;
    uint8_t lane[4] = {0, 1, 2, 3};   // the component each lane reads
};

enum class LinearOp : uint8_t { kNone, kMove, kMultiply, kAdd, kMultiplyAdd, kDot3, kDotH, kDot4, kOther };

// An instruction: M = op(A, B, C), L = C or nothing, then the writes of their lanes into temporaries.
struct LinearStep {
    LinearOperand a, b, c;
    LinearOp op = LinearOp::kNone;
    bool move_c = false;   // L = C
    struct Write {
        uint8_t reg = 0, mask = 0;   // mask bit n: lane n
        bool from_l = false;
    };
    Write writes[3];
    uint8_t write_count = 0;
};

struct PositionForm {
    enum class Kind : uint8_t { kFixed, kProgram };
    Kind kind = Kind::kFixed;
    std::vector<LinearStep> steps;   // kProgram: what makes r12's x, y and w before the viewport step
    std::vector<uint16_t> rows;      // the byte offsets of the float4s of the constants that clip_rows reads
};

// Null when the program's position is not of a known linear form.
std::unique_ptr<PositionForm> position_form(const SourceLines& vertex_source);

// The clip rows of a draw with this form: `constants` is the program's block as the game sends it, `bytes` of them;
// past them the block is zero (gpu_gxm.cpp). False when they are not finite.
bool clip_rows(const PositionForm& form, const void* constants, uint32_t bytes, ClipRows& out);

}  // namespace jet2::gxm
