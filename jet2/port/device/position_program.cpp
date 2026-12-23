#include "position_program.h"

#include <math.h>
#include <string.h>

#include <algorithm>

namespace jet2::device {

namespace {

using Operand = PositionProgram::Operand;
using Step = PositionProgram::Step;

constexpr uint8_t kReadsA = 1, kReadsB = 2, kReadsC = 4;
constexpr uint32_t kTemps = 13;       // r0-r11, and r12: the position
constexpr uint32_t kPosition = 12;
constexpr uint32_t kAddress = 13;     // a0's bit in the set of registers that matter
constexpr uint32_t kConstants = 192;
constexpr uint32_t kWholeMask = 0xF;
constexpr uint32_t kLoadAddress = 13; // the multiply half's operation that sets a0 instead of writing a result

uint32_t field(uint32_t word, int low, int bits) { return (word >> low) & ((1u << bits) - 1); }

// The multiply half writes a result for operations 1 (MOV) to 12 (SGE).
bool mac_writes(uint32_t mac) { return mac >= 1 && mac <= 12; }

// The operands each of those operations takes.
uint8_t mac_reads(uint32_t mac) {
    switch (mac) {
    case 1: return kReadsA;                        // MOV
    case 3: return kReadsA | kReadsC;              // ADD: A + C
    case 4: return kReadsA | kReadsB | kReadsC;    // MAD: A * B + C
    default: return kReadsA | kReadsB;             // MUL, DP3, DPH, DP4, DST, MIN, MAX, SLT, SGE
    }
}

// An instruction's fields, from the bits RunVertexProgram takes them from.
struct Fields {
    Operand a, b, c;
    uint32_t mac = 0, ilu = 0;
    uint32_t temp = 0;          // the temporary named for the results
    uint32_t mac_mask = 0, ilu_mask = 0, out_mask = 0;
    bool to_position = false;   // the output it writes is the position
    bool out_from_ilu = false;
    bool last = false;
};

// source: the operand's two "mux" bits (1 a temporary, 2 an input, 3 a constant, 0 nothing).
Operand operand(uint32_t source, uint32_t temp, uint32_t swizzle, uint32_t negate, uint32_t input, uint32_t constant,
                bool relative) {
    Operand o;
    o.negate = negate != 0;
    for (int lane = 0; lane < 4; lane++) o.lane[lane] = static_cast<uint8_t>((swizzle >> (6 - 2 * lane)) & 3);
    switch (source) {
    case 1:
        o.source = PositionProgram::kTemp;
        o.index = static_cast<uint8_t>(temp < kTemps ? temp : 0);   // a number past r12 reads r0
        break;
    case 2:
        o.source = PositionProgram::kInput;
        o.index = static_cast<uint8_t>(input);
        break;
    case 3:
        // without a0 the register is known now, and past c191 there is none: the operand reads zero
        o.source = !relative && constant >= kConstants ? PositionProgram::kZero : PositionProgram::kConstant;
        o.index = static_cast<uint8_t>(constant);
        o.relative = relative;
        break;
    default:
        break;
    }
    return o;
}

Fields decode(const uint32_t * in) {
    Fields f;
    // one input register and one constant register for all three operands
    const uint32_t input = field(in[1], 9, 4), constant = field(in[1], 13, 8);
    const bool relative = field(in[3], 1, 1) != 0;
    f.a = operand(field(in[2], 26, 2), field(in[2], 28, 4), field(in[1], 0, 8), field(in[1], 8, 1), input, constant,
                  relative);
    f.b = operand(field(in[2], 11, 2), field(in[2], 13, 4), field(in[2], 17, 8), field(in[2], 25, 1), input, constant,
                  relative);
    // C's temporary number is split over two words
    f.c = operand(field(in[3], 28, 2), field(in[2], 0, 2) << 2 | field(in[3], 30, 2), field(in[2], 2, 8),
                  field(in[2], 10, 1), input, constant, relative);
    f.mac = field(in[1], 21, 4);
    f.ilu = field(in[1], 25, 3);
    f.mac_mask = field(in[3], 24, 4);
    f.temp = field(in[3], 20, 4);
    f.ilu_mask = field(in[3], 16, 4);
    f.out_mask = field(in[3], 12, 4);
    // bit 11: the output address names an output register (not a constant); output 0 is the position
    f.to_position = field(in[3], 11, 1) != 0 && (field(in[3], 3, 8) & 15) == 0;
    f.out_from_ilu = field(in[3], 2, 1) != 0;
    f.last = field(in[3], 0, 1) != 0;
    return f;
}

uint32_t bit(uint32_t reg) { return 1u << reg; }

// The registers an operand's value comes from, as bits: a temporary, and a0 for a constant read through it.
uint32_t sources_of(const Operand & o) {
    if (o.source == PositionProgram::kTemp) return bit(o.index);
    if (o.source == PositionProgram::kConstant && o.relative) return bit(kAddress);
    return 0;
}

const float kNothing[4] = {};

inline void read(const Operand & o, const float r[kTemps][4], const float v[16][4], const float c[192][4], int a0,
                 float out[4]) {
    const float * from = kNothing;
    switch (o.source) {
    case PositionProgram::kTemp:
        from = r[o.index];
        break;
    case PositionProgram::kInput:
        from = v[o.index];
        break;
    case PositionProgram::kConstant: {
        // a0 can be any int (it comes from a float); the sum wraps as the port's -fwrapv makes RunVertexProgram's
        int index = o.index;
        if (o.relative) index = static_cast<int>(static_cast<uint32_t>(index) + static_cast<uint32_t>(a0));
        if (index >= 0 && index < static_cast<int>(kConstants)) from = c[index];
        break;
    }
    case PositionProgram::kZero:
        break;
    }
    // nothing, negated, is minus zero
    for (int lane = 0; lane < 4; lane++) out[lane] = o.negate ? -from[o.lane[lane]] : from[o.lane[lane]];
}

inline void write(float * to, const float * from, uint32_t mask) {
    for (int lane = 0; lane < 4; lane++)
        if (mask & (8u >> lane)) to[lane] = from[lane];   // x is the mask's top bit
}

template <typename Value>
inline void fill(float out[4], Value value_of_lane) {
    for (int lane = 0; lane < 4; lane++) out[lane] = value_of_lane(lane);
}

// The products of the first lanes, summed from x on: a dot product's bits depend on that order.
inline float dot(const float * a, const float * b, int lanes) {
    float sum = a[0] * b[0];
    for (int lane = 1; lane < lanes; lane++) sum += a[lane] * b[lane];
    return sum;
}

// The first half of an instruction works on all four lanes. Its operations by their code; kLoadAddress follows them.
enum Multiply : uint32_t { kMov = 1, kMul, kAdd, kMad, kDp3, kDph, kDp4, kDst, kMin, kMax, kSlt, kSge };

inline void multiply_half(uint32_t mac, const float A[4], const float B[4], const float C[4], float M[4]) {
    switch (mac) {
    case kMov: return fill(M, [=](int i) { return A[i]; });
    case kMul: return fill(M, [=](int i) { return A[i] * B[i]; });
    case kAdd: return fill(M, [=](int i) { return A[i] + C[i]; });
    case kMad: return fill(M, [=](int i) { return A[i] * B[i] + C[i]; });
    case kMin: return fill(M, [=](int i) { return B[i] < A[i] ? B[i] : A[i]; });
    case kMax: return fill(M, [=](int i) { return A[i] < B[i] ? B[i] : A[i]; });
    case kSlt: return fill(M, [=](int i) { return float(A[i] < B[i]); });
    case kSge: return fill(M, [=](int i) { return float(A[i] >= B[i]); });
    case kDp3: return fill(M, [sum = dot(A, B, 3)](int) { return sum; });
    case kDph: return fill(M, [sum = dot(A, B, 3) + B[3]](int) { return sum; });
    case kDp4: return fill(M, [sum = dot(A, B, 4)](int) { return sum; });
    case kDst: {   // for a light's falloff, from (-, d*d, d*d, -) and (-, 1/d, -, 1/d)
        const float falloff[4] = {1.0f, A[1] * B[1], A[2], B[3]};
        return write(M, falloff, kWholeMask);
    }
    }
}

// What Jet2 has instead of an infinity, and the greatest power LIT raises to: the results are to be its.
constexpr float kInstead = 1e38f, kGreatestPower = 127.9961f;

inline float reciprocal(float x) { return x == 0 ? kInstead : 1.0f / x; }

// The second half makes one number, or a few, of C alone.
enum Scalar : uint32_t { kCopy = 1, kRcp, kRcc, kRsq, kExp, kLog, kLit };

inline void other_half(uint32_t ilu, const float C[4], float L[4]) {
    const float x = C[0];
    switch (ilu) {
    case kCopy: return write(L, C, kWholeMask);
    case kRcp:
    case kRcc: return fill(L, [value = reciprocal(x)](int) { return value; });   // Jet2 does not clamp RCC's
    case kRsq: return fill(L, [value = reciprocal(sqrtf(fabsf(x)))](int) { return value; });
    case kExp: {
        const float whole = floorf(x);
        const float powers[4] = {exp2f(whole), x - whole, exp2f(x), 1.0f};
        return write(L, powers, kWholeMask);
    }
    case kLog: {
        const float size = fabsf(x);
        float logarithms[4] = {-kInstead, 1.0f, -kInstead, 1.0f};   // of zero
        if (size != 0) {
            logarithms[2] = log2f(size);
            logarithms[0] = floorf(logarithms[2]);
            logarithms[1] = size / exp2f(logarithms[0]);
        }
        return write(L, logarithms, kWholeMask);
    }
    case kLit: {   // x: how much the light faces the surface, y: how much its reflection faces the eye, w: the shine
        const bool faces = x > 0, shines = faces && C[1] > 0;
        const float power = std::clamp(C[3], -kGreatestPower, kGreatestPower);
        const float light[4] = {1.0f, faces ? x : 0.0f, shines ? powf(C[1], power) : 0.0f, 1.0f};
        return write(L, light, kWholeMask);
    }
    }
}

}  // namespace

void PositionProgram::build(const uint32_t * words, uint32_t instructions, Keep keep) {
    steps_.clear();
    std::vector<Fields> program;
    for (uint32_t n = 0; n < instructions; n++) {
        program.push_back(decode(words + 4 * n));
        const Fields & f = program.back();
        if (f.last) break;
    }

    // From the last instruction to the first. `matters` holds the registers whose value at this point of the program
    // can still reach the position at its end: at the end, only the position register itself.
    uint32_t matters = bit(kPosition);
    const bool everything = keep == Keep::kEverything;
    auto wanted = [&](uint32_t reg) { return everything || (matters & bit(reg)) != 0; };
    std::vector<Step> kept;   // the last instruction first
    for (size_t n = program.size(); n-- > 0;) {
        const Fields & f = program[n];
        // What RunVertexProgram does with the two halves' results:
        const bool mac = mac_writes(f.mac);
        const bool writes_temp = mac && f.mac_mask && f.temp < kTemps;
        const bool writes_ilu_temp = f.ilu && f.ilu_mask;
        // beside any operation of the multiply half, the other half's result goes to r1
        const uint32_t ilu_temp = f.mac ? 1 : f.temp < kTemps ? f.temp : 0;
        const bool writes_position = f.out_mask && f.to_position && (f.out_from_ilu ? f.ilu != 0 : mac);
        const bool sets_address = f.mac == kLoadAddress;

        const bool need_mac =
            (writes_temp && wanted(f.temp)) || (writes_position && !f.out_from_ilu && wanted(kPosition));
        const bool need_ilu =
            (writes_ilu_temp && wanted(ilu_temp)) || (writes_position && f.out_from_ilu && wanted(kPosition));
        const bool need_address = sets_address && wanted(kAddress);
        if (!need_mac && !need_ilu && !need_address) continue;

        Step step;
        step.a = f.a;
        step.b = f.b;
        step.c = f.c;
        if (need_mac) {
            step.mac = static_cast<uint8_t>(f.mac);
            step.reads |= mac_reads(f.mac);
            if (writes_temp) {
                step.temp = static_cast<uint8_t>(f.temp);
                step.temp_mask = static_cast<uint8_t>(f.mac_mask);
            }
        }
        if (need_ilu) {
            step.ilu = static_cast<uint8_t>(f.ilu);
            step.reads |= kReadsC;
            if (writes_ilu_temp) {
                step.ilu_temp = static_cast<uint8_t>(ilu_temp);
                step.ilu_mask = static_cast<uint8_t>(f.ilu_mask);
            }
        }
        if (need_address) {
            step.sets_address = true;
            step.reads |= kReadsA;
        }
        if (writes_position && (f.out_from_ilu ? need_ilu : need_mac)) {
            step.out_mask = static_cast<uint8_t>(f.out_mask);
            step.out_from_ilu = f.out_from_ilu;
        }
        kept.push_back(step);

        // A register this instruction writes in all four lanes holds nothing from before it...
        uint32_t written[kTemps] = {};
        written[step.temp] |= step.temp_mask;
        written[step.ilu_temp] |= step.ilu_mask;
        written[kPosition] |= step.out_mask;
        for (uint32_t reg = 0; reg < kTemps; reg++)
            if (written[reg] == kWholeMask) matters &= ~bit(reg);
        if (step.sets_address) matters &= ~bit(kAddress);
        // ...and what the instruction reads to make it matters from here back.
        if (step.reads & kReadsA) matters |= sources_of(step.a);
        if (step.reads & kReadsB) matters |= sources_of(step.b);
        if (step.reads & kReadsC) matters |= sources_of(step.c);
    }
    steps_.assign(kept.rbegin(), kept.rend());
}

void PositionProgram::run(const float v[16][4], const float c[192][4], float pos[4]) const {
    float r[kTemps][4] = {};
    int a0 = 0;
    for (const Step & step : steps_) {
        float A[4] = {}, B[4] = {}, C[4] = {}, M[4] = {}, L[4] = {};
        if (step.reads & kReadsA) read(step.a, r, v, c, a0, A);
        if (step.reads & kReadsB) read(step.b, r, v, c, a0, B);
        if (step.reads & kReadsC) read(step.c, r, v, c, a0, C);
        if (step.mac) multiply_half(step.mac, A, B, C, M);
        if (step.ilu) other_half(step.ilu, C, L);
        if (step.sets_address) a0 = static_cast<int>(floorf(A[0] + 0.001f));
        // The writes in RunVertexProgram's order: where two of one instruction meet in a lane, the later one stays.
        if (step.temp_mask) write(r[step.temp], M, step.temp_mask);
        if (step.ilu_mask) write(r[step.ilu_temp], L, step.ilu_mask);
        if (step.out_mask) write(r[kPosition], step.out_from_ilu ? L : M, step.out_mask);
    }
    memcpy(pos, r[kPosition], sizeof r[kPosition]);
}

}  // namespace jet2::device
