#include "position_form.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

namespace jet2::gxm {
namespace {

// The block's layout (device.cpp's VertexHeader, then a program's c[] or the fixed pipeline's matrices).
constexpr uint32_t kScreen = 0, kScreenView = 16, kDepthRange = 32, kDefaults = 64, kAfterHeader = 320;
constexpr uint32_t kRow = 16;
constexpr uint32_t kViewportScale = 58, kViewportOffset = 59;
constexpr uint32_t kTemps = 13, kPositionRegister = 12;

// ---- reading the text ---------------------------------------------------------------------------------------------

std::string_view trimmed(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

bool starts(std::string_view s, std::string_view prefix) { return s.substr(0, prefix.size()) == prefix; }

// The program's lines, without their comments, the empty ones left out.
std::vector<std::string_view> lines_of(std::string_view text) {
    std::vector<std::string_view> lines;
    while (!text.empty()) {
        const size_t end = text.find('\n');
        std::string_view line = text.substr(0, end);
        text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
        const size_t comment = line.find("//");
        if (comment != std::string_view::npos) line = line.substr(0, comment);
        line = trimmed(line);
        if (!line.empty()) lines.push_back(line);
    }
    return lines;
}

size_t find_line(const std::vector<std::string_view>& lines, size_t from, std::string_view line) {
    for (size_t i = from; i < lines.size(); ++i)
        if (lines[i] == line) return i;
    return lines.size();
}

// Whether `line` gives `name` a value, with or without a type before it and a mask after it.
bool assigns(std::string_view line, std::string_view name) {
    for (const std::string_view type : {"float4 ", "float3 ", "float2 ", "float ", "int "})
        if (starts(line, type)) {
            line = trimmed(line.substr(type.size()));
            break;
        }
    if (!starts(line, name)) return false;
    std::string_view rest = line.substr(name.size());
    if (!rest.empty() && rest.front() == '.') {
        rest.remove_prefix(1);
        while (!rest.empty() && std::strchr("xyzw", rest.front()) != nullptr) rest.remove_prefix(1);
    }
    rest = trimmed(rest);
    return rest.size() > 1 && rest[0] == '=' && rest[1] != '=';
}

// The constant block's first members, which both kinds share, then `next`.
bool header_then(const std::vector<std::string_view>& lines, std::string_view next_prefix) {
    const size_t open = find_line(lines, 0, "cbuffer VSC : register(b0) {");
    const std::string_view members[] = {"float4 screen;", "float4 screenView;", "float4 depthRange;",
                                        "float4 reverse;", "float4 defaults[16];"};
    if (open + 6 >= lines.size()) return false;
    for (size_t i = 0; i < 5; ++i)
        if (lines[open + 1 + i] != members[i]) return false;
    return starts(lines[open + 6], next_prefix);
}

// ---- the fixed function pipeline ----------------------------------------------------------------------------------

bool fixed_form(const std::vector<std::string_view>& lines, size_t main) {
    if (!header_then(lines, "row_major float4x4 worldViewProjection;")) return false;
    const std::string_view wanted[] = {
        "float4 position = float4(v0.xyz, 1);",
        "float4 clip = mul(position, worldViewProjection);",
        "float sx = clip.x * screenView.z * 0.5 + clip.w * (screenView.x + screenView.z * 0.5);",
        "float sy = -clip.y * screenView.w * 0.5 + clip.w * (screenView.y + screenView.w * 0.5);",
        "float cx = sx * screen.x - clip.w;",
        "float cy = clip.w - sy * screen.y;",
        "o.pos = float4(cx * screen.z + screen.w * clip.w, cy, z, clip.w);",
    };
    size_t at = main;
    for (const std::string_view line : wanted) {
        at = find_line(lines, at, line);
        if (at == lines.size()) return false;
    }
    if (find_line(lines, main, "float4 v0 = i.a0;") == lines.size()) return false;
    // nothing else gives any of them, or what they are made of, a value
    for (const std::string_view name : {"v0", "position", "clip", "sx", "sy", "cx", "cy", "o.pos", "screen",
                                        "screenView", "worldViewProjection"}) {
        int times = 0;
        for (size_t i = main; i < lines.size(); ++i) times += assigns(lines[i], name);
        const bool a_constant = name == "screen" || name == "screenView" || name == "worldViewProjection";
        if (times != (a_constant ? 0 : 1)) return false;
    }
    return true;
}

// ---- NV2A programs ------------------------------------------------------------------------------------------------

bool number(std::string_view text, uint32_t& value) {
    if (text.empty() || text.size() > 4) return false;
    value = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') return false;
        value = value * 10 + static_cast<uint32_t>(c - '0');
    }
    return true;
}

int lane_of(char c) {
    return c == 'x' ? 0 : c == 'y' ? 1 : c == 'z' ? 2 : c == 'w' ? 3 : -1;
}

// What each input register is, from the lines before the instructions.
struct Inputs {
    LinearOperand::From from[16] = {};
};

// "(v0.xyzw)", "(-c[96].xxxx)", "(Constant(107 + a0).xyzw)", "(float4(0,0,0,0).xyzw)"
bool operand(std::string_view text, const Inputs& inputs, LinearOperand& out) {
    text = trimmed(text);
    if (text.size() < 7 || text.front() != '(' || text.back() != ')') return false;
    text = text.substr(1, text.size() - 2);
    if (text.front() == '-') {
        out.negate = true;
        text.remove_prefix(1);
    }
    if (text.size() < 6 || text[text.size() - 5] != '.') return false;
    for (int i = 0; i < 4; ++i) {
        const int lane = lane_of(text[text.size() - 4 + static_cast<size_t>(i)]);
        if (lane < 0) return false;
        out.lane[i] = static_cast<uint8_t>(lane);
    }
    const std::string_view name = text.substr(0, text.size() - 5);
    uint32_t n = 0;
    if (name == "float4(0,0,0,0)") {
        out.from = LinearOperand::From::kZero;
    } else if (starts(name, "Constant(")) {
        out.from = LinearOperand::From::kOther;   // through a0, which is a vertex's
    } else if (starts(name, "c[") && name.back() == ']') {
        if (!number(name.substr(2, name.size() - 3), n) || n >= 192) return false;
        out.from = LinearOperand::From::kConstant;
        out.index = static_cast<uint8_t>(n);
    } else if (name.front() == 'r' && number(name.substr(1), n) && n < kTemps) {
        out.from = LinearOperand::From::kTemp;
        out.index = static_cast<uint8_t>(n);
    } else if (name.front() == 'v' && number(name.substr(1), n) && n < 16) {
        out.from = inputs.from[n];
        out.index = static_cast<uint8_t>(n);
    } else {
        return false;
    }
    return true;
}

// "float4 A = (..), B = (..), C = (..);"
bool operands(std::string_view line, const Inputs& inputs, LinearStep& step) {
    if (!starts(line, "float4 A = ") || line.back() != ';') return false;
    line = line.substr(11, line.size() - 12);
    const size_t b = line.find(", B = "), c = line.find(", C = ");
    if (b == std::string_view::npos || c == std::string_view::npos || c < b) return false;
    return operand(line.substr(0, b), inputs, step.a) && operand(line.substr(b + 6, c - b - 6), inputs, step.b) &&
           operand(line.substr(c + 6), inputs, step.c);
}

LinearOp op_of(std::string_view text) {
    if (text == "A") return LinearOp::kMove;
    if (text == "Mul(A, B)") return LinearOp::kMultiply;
    if (text == "A + C") return LinearOp::kAdd;
    if (text == "Mul(A, B) + C") return LinearOp::kMultiplyAdd;
    if (text == "dot(A.xyz, B.xyz).xxxx") return LinearOp::kDot3;
    if (text == "(dot(A.xyz, B.xyz) + B.w).xxxx") return LinearOp::kDotH;
    if (text == "dot(A, B).xxxx") return LinearOp::kDot4;
    return LinearOp::kOther;
}

// The writes of one instruction: a temporary's (kept), an output's (passed by, but r12's) or a0's.
struct Instruction {
    LinearStep step;
    bool rcc_of_w = false;   // L = Rcc(C.x)
    bool writes_address = false;
};

bool write_line(std::string_view line, Instruction& out) {
    if (line == "a0 = (int)floor(A.x + 0.001);") {
        out.writes_address = true;
        return true;
    }
    const size_t equals = line.find(" = ");
    if (equals == std::string_view::npos || line.back() != ';') return false;
    const std::string_view target = line.substr(0, equals);
    const std::string_view value = line.substr(equals + 3, line.size() - equals - 4);
    const size_t dot = target.find('.');
    if (dot == std::string_view::npos || value.size() < 3 || (value[0] != 'M' && value[0] != 'L') || value[1] != '.' ||
        value.substr(2) != target.substr(dot + 1))
        return false;
    uint8_t mask = 0;
    for (const char c : target.substr(dot + 1)) {
        const int lane = lane_of(c);
        if (lane < 0) return false;
        mask |= static_cast<uint8_t>(1u << lane);
    }
    const std::string_view name = target.substr(0, dot);
    uint32_t n = 0;
    if (name.front() == 'o') return true;   // an output register: nothing the position is made of
    if (name.front() != 'r' || !number(name.substr(1), n) || n >= kTemps || out.step.write_count == 3) return false;
    out.step.writes[out.step.write_count++] = {static_cast<uint8_t>(n), mask, value[0] == 'L'};
    return true;
}

// The instruction between "{" at lines[at] and its "}"; `at` is left past the "}".
bool instruction(const std::vector<std::string_view>& lines, size_t& at, const Inputs& inputs, Instruction& out) {
    if (at + 2 >= lines.size() || lines[at] != "{" || !operands(lines[at + 1], inputs, out.step)) return false;
    for (at += 2; at < lines.size() && lines[at] != "}"; ++at) {
        const std::string_view line = lines[at];
        if (starts(line, "float4 M = ")) {
            out.step.op = op_of(line.substr(11, line.size() - 12));
        } else if (starts(line, "float4 L = ")) {
            const std::string_view what = line.substr(11, line.size() - 12);
            out.step.move_c = what == "C";
            out.rcc_of_w = what == "Rcc(C.x).xxxx";
        } else if (!write_line(line, out)) {
            return false;
        }
    }
    if (at == lines.size()) return false;
    ++at;
    return true;
}

bool same_operand(const LinearOperand& o, LinearOperand::From from, uint8_t index, const char* swizzle) {
    if (o.from != from || o.index != index || o.negate) return false;
    for (int i = 0; i < 4; ++i)
        if (o.lane[i] != lane_of(swizzle[i])) return false;
    return true;
}

bool writes_only(const LinearStep& step, uint8_t reg, uint8_t mask, bool from_l) {
    for (uint8_t i = 0; i < step.write_count; ++i)
        if (step.writes[i].reg == reg && step.writes[i].mask == mask && step.writes[i].from_l == from_l) return true;
    return false;
}

// The console's viewport step, in its two instructions.
bool viewport_first(const Instruction& i) {
    using From = LinearOperand::From;
    return same_operand(i.step.a, From::kTemp, kPositionRegister, "xyzw") &&
           same_operand(i.step.b, From::kConstant, kViewportScale, "xyzw") &&
           same_operand(i.step.c, From::kTemp, kPositionRegister, "wwww") && i.step.op == LinearOp::kMultiply &&
           i.rcc_of_w && i.step.write_count == 2 && writes_only(i.step, 1, 1, true) &&
           writes_only(i.step, kPositionRegister, 7, false);
}

bool viewport_second(const Instruction& i) {
    using From = LinearOperand::From;
    return same_operand(i.step.a, From::kTemp, kPositionRegister, "xyzw") &&
           same_operand(i.step.b, From::kTemp, 1, "xxxx") &&
           same_operand(i.step.c, From::kConstant, kViewportOffset, "xyzw") && i.step.op == LinearOp::kMultiplyAdd &&
           i.step.write_count == 1 && writes_only(i.step, kPositionRegister, 7, false);
}

// ---- which lanes depend on what ----

// How a number depends on the vertex.
enum class Kind : uint8_t { kConstant, kLinear, kOther };
Kind join(Kind a, Kind b) { return a > b ? a : b; }
Kind product(Kind a, Kind b) { return a == Kind::kLinear && b == Kind::kLinear ? Kind::kOther : join(a, b); }

// The lanes of the operands that lane `lane` of M reads, as lane numbers after the swizzle: bit n of a, b, c.
struct Reads {
    uint8_t a = 0, b = 0, c = 0;
};

Reads m_reads(LinearOp op, int lane) {
    const uint8_t one = static_cast<uint8_t>(1u << lane);
    switch (op) {
        case LinearOp::kMove: return {one, 0, 0};
        case LinearOp::kMultiply: return {one, one, 0};
        case LinearOp::kAdd: return {one, 0, one};
        case LinearOp::kMultiplyAdd: return {one, one, one};
        case LinearOp::kDot3: return {7, 7, 0};
        case LinearOp::kDotH: return {7, 15, 0};
        case LinearOp::kDot4: return {15, 15, 0};
        default: return {};
    }
}

using Kinds = Kind[kTemps][4];

Kind operand_kind(const LinearOperand& o, int lane, const Kinds& kinds) {
    switch (o.from) {
        case LinearOperand::From::kTemp: return kinds[o.index][o.lane[lane]];
        // the position attribute's w is 1 (runs.h)
        case LinearOperand::From::kPosition: return o.lane[lane] == 3 ? Kind::kConstant : Kind::kLinear;
        case LinearOperand::From::kOther: return Kind::kOther;
        default: return Kind::kConstant;
    }
}

Kind m_kind(const LinearStep& s, int lane, const Kinds& kinds) {
    const Reads reads = m_reads(s.op, lane);
    switch (s.op) {
        case LinearOp::kMove: return operand_kind(s.a, lane, kinds);
        case LinearOp::kMultiply: return product(operand_kind(s.a, lane, kinds), operand_kind(s.b, lane, kinds));
        case LinearOp::kAdd: return join(operand_kind(s.a, lane, kinds), operand_kind(s.c, lane, kinds));
        case LinearOp::kMultiplyAdd:
            return join(product(operand_kind(s.a, lane, kinds), operand_kind(s.b, lane, kinds)),
                        operand_kind(s.c, lane, kinds));
        case LinearOp::kDot3:
        case LinearOp::kDotH:
        case LinearOp::kDot4: {
            Kind kind = Kind::kConstant;
            for (int i = 0; i < 4; ++i)
                if (reads.a >> i & 1) kind = join(kind, product(operand_kind(s.a, i, kinds), operand_kind(s.b, i, kinds)));
            if (s.op == LinearOp::kDotH) kind = join(kind, operand_kind(s.b, 3, kinds));
            return kind;
        }
        default: return Kind::kOther;
    }
}

void apply_kinds(const LinearStep& s, Kinds& kinds) {
    Kind m[4], l[4];
    for (int lane = 0; lane < 4; ++lane) {
        m[lane] = m_kind(s, lane, kinds);
        l[lane] = s.move_c ? operand_kind(s.c, lane, kinds) : Kind::kOther;
    }
    for (uint8_t i = 0; i < s.write_count; ++i) {
        const LinearStep::Write& w = s.writes[i];
        for (int lane = 0; lane < 4; ++lane)
            if (w.mask >> lane & 1) kinds[w.reg][lane] = w.from_l ? l[lane] : m[lane];
    }
}

// The lanes of temporaries that must be known: bit reg * 4 + lane.
void need(uint64_t& needed, const LinearOperand& o, uint8_t lanes) {
    if (o.from != LinearOperand::From::kTemp) return;
    for (int lane = 0; lane < 4; ++lane)
        if (lanes >> lane & 1) needed |= uint64_t{1} << (o.index * 4 + o.lane[lane]);
}

// The instructions of `all` that make the needed lanes, in order.
std::vector<LinearStep> slice(const std::vector<LinearStep>& all, uint64_t needed) {
    std::vector<LinearStep> kept;
    for (size_t n = all.size(); n-- > 0;) {
        LinearStep s = all[n];
        uint8_t m_lanes = 0, l_lanes = 0;
        uint64_t written = 0;
        for (uint8_t i = 0; i < s.write_count; ++i)
            for (int lane = 0; lane < 4; ++lane) {
                const uint64_t bit = uint64_t{1} << (s.writes[i].reg * 4 + lane);
                if (!(s.writes[i].mask >> lane & 1) || !(needed & bit)) continue;
                (s.writes[i].from_l ? l_lanes : m_lanes) |= static_cast<uint8_t>(1u << lane);
                written |= bit;
            }
        if (written == 0) continue;
        needed &= ~written;
        for (int lane = 0; lane < 4; ++lane) {
            if (!(m_lanes >> lane & 1)) continue;
            const Reads reads = m_reads(s.op, lane);
            need(needed, s.a, reads.a);
            need(needed, s.b, reads.b);
            need(needed, s.c, reads.c);
        }
        need(needed, s.c, l_lanes);
        if (m_lanes == 0) s.op = LinearOp::kNone;
        if (l_lanes == 0) s.move_c = false;
        kept.push_back(s);
    }
    return {kept.rbegin(), kept.rend()};
}

// The lines after the instructions: the program's end as shaders.cpp writes it.
bool program_tail(const std::vector<std::string_view>& lines, size_t at) {
    const std::string_view first[] = {
        "V2P o;", "float w = r12.w;", "if (w == 0) w = 1;", "if (abs(w) < 1e-10) w = 1e-10;",
        "float2 ndc = float2(r12.x * screen.x - 1 + depthRange.z, 1 - r12.y * screen.y - depthRange.w);"};
    if (at + 5 > lines.size()) return false;
    for (size_t i = 0; i < 5; ++i)
        if (lines[at + i] != first[i]) return false;
    at += 5;
    const size_t position =
        find_line(lines, at, "o.pos = float4((ndc.x * screen.z + screen.w) * w, ndc.y * w, zr + reverse.w * w, w);");
    if (position == lines.size()) return false;
    for (size_t i = at; i < lines.size(); ++i)
        if (assigns(lines[i], "r12") || assigns(lines[i], "w") || assigns(lines[i], "ndc") ||
            (i != position && assigns(lines[i], "o.pos")) || assigns(lines[i], "screen") ||
            assigns(lines[i], "depthRange"))
            return false;
    return true;
}

bool program_steps(const std::vector<std::string_view>& lines, size_t at, std::vector<LinearStep>& steps) {
    if (!header_then(lines, "float4 c[")) return false;
    Inputs inputs;
    for (int n = 0; n < 16; ++n) inputs.from[n] = LinearOperand::From::kOther;
    // the declarations: the input registers, the temporaries and the outputs
    for (; at < lines.size() && lines[at] != "{"; ++at) {
        const std::string_view line = lines[at];
        uint32_t n = 0;
        const size_t equals = line.find(" = ");
        if (starts(line, "float4 v") && equals != std::string_view::npos &&
            number(line.substr(8, equals - 8), n) && n < 16) {
            const std::string_view value = line.substr(equals + 3);
            if (value == "i.a0;") inputs.from[n] = n == 0 ? LinearOperand::From::kPosition : LinearOperand::From::kOther;
            else if (starts(value, "defaults[")) inputs.from[n] = LinearOperand::From::kDefault;
            else if (starts(value, "i.a")) inputs.from[n] = LinearOperand::From::kOther;
            else return false;
            continue;
        }
        if (!(starts(line, "float4 r") || starts(line, "float4 o") || line == "int a0 = 0;")) return false;
    }
    if (inputs.from[0] != LinearOperand::From::kPosition) return false;

    Kinds kinds = {};
    std::vector<LinearStep> before;   // the viewport step
    Kind position[4] = {};
    int stage = 0;   // 0 before the viewport step, 1 between its instructions, 2 after
    while (at < lines.size() && lines[at] == "{") {
        Instruction i;
        if (!instruction(lines, at, inputs, i)) return false;
        const LinearStep& s = i.step;
        bool writes_position = false, writes_r1 = false;
        for (uint8_t w = 0; w < s.write_count; ++w) {
            writes_position |= s.writes[w].reg == kPositionRegister;
            writes_r1 |= s.writes[w].reg == 1 && (s.writes[w].mask & 1);
        }
        if (stage == 0 && viewport_first(i)) {
            for (int lane = 0; lane < 4; ++lane) position[lane] = kinds[kPositionRegister][lane];
            stage = 1;
        } else if (stage == 1 && viewport_second(i)) {
            stage = 2;
        } else if (stage == 0) {
            apply_kinds(s, kinds);
            before.push_back(s);
        } else if (writes_position || (stage == 1 && writes_r1)) {
            return false;
        }
    }
    if (stage != 2 || !program_tail(lines, at)) return false;
    if (position[0] == Kind::kOther || position[1] == Kind::kOther || position[3] == Kind::kOther) return false;
    // r12's x, y and w
    steps = slice(before, (uint64_t{1} | uint64_t{2} | uint64_t{8}) << (kPositionRegister * 4));
    // a step of an operation that is not linear cannot be run, whatever its operands
    for (const LinearStep& s : steps)
        if (s.op == LinearOp::kOther) return false;
    return true;
}

// ---- a draw -------------------------------------------------------------------------------------------------------

// A float4 row of the block; zero past the game's constants.
void row_of(const void* constants, uint32_t bytes, uint32_t offset, double out[4]) {
    float values[4] = {};
    if (offset < bytes)
        std::memcpy(values, static_cast<const uint8_t*>(constants) + offset,
                    bytes - offset < sizeof values ? bytes - offset : sizeof values);
    for (int i = 0; i < 4; ++i) out[i] = values[i];
}

// A number as a linear function of the position: c[0] x + c[1] y + c[2] z + c[3].
struct Affine {
    double c[4];
    bool constant() const { return c[0] == 0 && c[1] == 0 && c[2] == 0; }
};

Affine add(const Affine& a, const Affine& b) {
    return {{a.c[0] + b.c[0], a.c[1] + b.c[1], a.c[2] + b.c[2], a.c[3] + b.c[3]}};
}

// One of the two is a constant (position_form's kinds).
Affine multiply(const Affine& a, const Affine& b) {
    const Affine& k = a.constant() ? a : b;
    const Affine& v = a.constant() ? b : a;
    return {{v.c[0] * k.c[3], v.c[1] * k.c[3], v.c[2] * k.c[3], v.c[3] * k.c[3]}};
}

struct Registers {
    Affine r[kTemps][4];
};

void read(const LinearOperand& o, const Registers& registers, const void* constants, uint32_t bytes, Affine out[4]) {
    double row[4] = {};
    if (o.from == LinearOperand::From::kConstant)
        row_of(constants, bytes, kAfterHeader + o.index * kRow, row);
    else if (o.from == LinearOperand::From::kDefault)
        row_of(constants, bytes, kDefaults + o.index * kRow, row);
    for (int i = 0; i < 4; ++i) {
        const int lane = o.lane[i];
        Affine a = {{0, 0, 0, 0}};
        if (o.from == LinearOperand::From::kTemp) {
            a = registers.r[o.index][lane];
        } else if (o.from == LinearOperand::From::kPosition) {
            a.c[lane] = 1;
        } else {
            a.c[3] = row[lane];
        }
        if (o.negate)
            for (double& c : a.c) c = -c;
        out[i] = a;
    }
}

void run_step(const LinearStep& s, Registers& registers, const void* constants, uint32_t bytes) {
    Affine a[4], b[4], c[4], m[4] = {};
    read(s.a, registers, constants, bytes, a);
    read(s.b, registers, constants, bytes, b);
    read(s.c, registers, constants, bytes, c);
    switch (s.op) {
        case LinearOp::kMove:
            for (int i = 0; i < 4; ++i) m[i] = a[i];
            break;
        case LinearOp::kMultiply:
            for (int i = 0; i < 4; ++i) m[i] = multiply(a[i], b[i]);
            break;
        case LinearOp::kAdd:
            for (int i = 0; i < 4; ++i) m[i] = add(a[i], c[i]);
            break;
        case LinearOp::kMultiplyAdd:
            for (int i = 0; i < 4; ++i) m[i] = add(multiply(a[i], b[i]), c[i]);
            break;
        case LinearOp::kDot3:
        case LinearOp::kDotH:
        case LinearOp::kDot4: {
            Affine sum = add(add(multiply(a[0], b[0]), multiply(a[1], b[1])), multiply(a[2], b[2]));
            if (s.op == LinearOp::kDotH) sum = add(sum, b[3]);
            if (s.op == LinearOp::kDot4) sum = add(sum, multiply(a[3], b[3]));
            for (int i = 0; i < 4; ++i) m[i] = sum;
            break;
        }
        default:
            break;
    }
    for (uint8_t w = 0; w < s.write_count; ++w)
        for (int lane = 0; lane < 4; ++lane)
            if (s.writes[w].mask >> lane & 1) registers.r[s.writes[w].reg][lane] = s.writes[w].from_l ? c[lane] : m[lane];
}

bool finite(const ClipRows& rows) {
    for (int i = 0; i < 4; ++i)
        if (!std::isfinite(rows.x[i]) || !std::isfinite(rows.y[i]) || !std::isfinite(rows.w[i])) return false;
    return true;
}

// The float4s of the constants that clip_rows reads for `form`, each once.
std::unique_ptr<PositionForm> with_rows(std::unique_ptr<PositionForm> form) {
    const auto add = [&form](uint32_t offset) {
        const auto row = static_cast<uint16_t>(offset);
        if (std::find(form->rows.begin(), form->rows.end(), row) == form->rows.end()) form->rows.push_back(row);
    };
    add(kScreen);
    add(kDepthRange);
    if (form->kind == PositionForm::Kind::kFixed) {
        add(kScreenView);
        for (uint32_t i = 0; i < 4; ++i) add(kAfterHeader + i * kRow);
        return form;
    }
    add(kAfterHeader + kViewportScale * kRow);
    add(kAfterHeader + kViewportOffset * kRow);
    for (const LinearStep& step : form->steps)
        for (const LinearOperand* operand : {&step.a, &step.b, &step.c}) {
            if (operand->from == LinearOperand::From::kConstant) add(kAfterHeader + operand->index * kRow);
            if (operand->from == LinearOperand::From::kDefault) add(kDefaults + operand->index * kRow);
        }
    return form;
}

}  // namespace

std::unique_ptr<PositionForm> position_form(std::string_view vertex_hlsl) {
    const std::vector<std::string_view> lines = lines_of(vertex_hlsl);
    const size_t main = find_line(lines, 0, "V2P main(VIn i) {");
    if (main == lines.size()) return nullptr;
    auto form = std::make_unique<PositionForm>();
    if (fixed_form(lines, main)) {
        form->kind = PositionForm::Kind::kFixed;
        return with_rows(std::move(form));
    }
    form->kind = PositionForm::Kind::kProgram;
    if (program_steps(lines, main + 1, form->steps)) return with_rows(std::move(form));
    return nullptr;
}

bool clip_rows(const PositionForm& form, const void* constants, uint32_t bytes, ClipRows& out) {
    double screen[4], depth[4];
    row_of(constants, bytes, kScreen, screen);
    row_of(constants, bytes, kDepthRange, depth);
    if (form.kind == PositionForm::Kind::kFixed) {
        double view[4], matrix[4][4];
        row_of(constants, bytes, kScreenView, view);
        for (uint32_t i = 0; i < 4; ++i) row_of(constants, bytes, kAfterHeader + i * kRow, matrix[i]);
        const double sx_clip = view[2] * 0.5, sx_w = view[0] + view[2] * 0.5;
        const double sy_clip = -view[3] * 0.5, sy_w = view[1] + view[3] * 0.5;
        for (int i = 0; i < 4; ++i) {
            // row_major: mul(p, M)[j] = sum of p[i] M[i][j], M[i] the block's row i
            const double clip_x = matrix[i][0], clip_y = matrix[i][1], clip_w = matrix[i][3];
            const double sx = clip_x * sx_clip + clip_w * sx_w, sy = clip_y * sy_clip + clip_w * sy_w;
            out.x[i] = (sx * screen[0] - clip_w) * screen[2] + screen[3] * clip_w;
            out.y[i] = clip_w - sy * screen[1];
            out.w[i] = clip_w;
        }
        return finite(out);
    }
    Registers registers = {};
    for (const LinearStep& s : form.steps) run_step(s, registers, constants, bytes);
    double scale[4], offset[4];
    row_of(constants, bytes, kAfterHeader + kViewportScale * kRow, scale);
    row_of(constants, bytes, kAfterHeader + kViewportOffset * kRow, offset);
    for (int i = 0; i < 4; ++i) {
        const double x = registers.r[kPositionRegister][0].c[i], y = registers.r[kPositionRegister][1].c[i];
        const double w = registers.r[kPositionRegister][3].c[i];
        // r12.x after the step is x scale.x / w + offset.x, and o.pos.x is ((r12.x screen.x - 1 + depthRange.z)
        // screen.z + screen.w) w: the w cancels the 1/w. The same for y.
        out.x[i] = x * scale[0] * screen[0] * screen[2] +
                   w * ((offset[0] * screen[0] - 1 + depth[2]) * screen[2] + screen[3]);
        out.y[i] = -y * scale[1] * screen[1] + w * (1 - offset[1] * screen[1] - depth[3]);
        out.w[i] = w;
    }
    return finite(out);
}

}  // namespace jet2::gxm
