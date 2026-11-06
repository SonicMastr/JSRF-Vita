// M16-D3/D8: shared decoded instruction emission for GLSL ES and native Cg.
// Backend declarations/types differ; NV2A source/destination rules do not.
#include "xshader/glsl_vertex.h"
#include "xshader/cg_vertex.h"
#include "nv2a_ops.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <limits>
#include <utility>

namespace xshader {
bool vertex_value_bounded(float value) {
    // float32 bits of 2^kBoundedBindingExponent: biased exponent 127 + 24, no
    // mantissa. Every larger finite magnitude, infinity and NaN compares above
    // it as an unsigned integer once the sign bit is cleared.
    constexpr uint32_t kLimitBits = uint32_t(127 + kBoundedBindingExponent) << 23;
    static_assert(kLimitBits == 0x4B800000u, "2^24 is 0x4B800000");
    static_assert(kLimitBits == kBoundedMagnitudeBits, "the header's limit is this function's");
    uint32_t bits = 0;
    static_assert(sizeof value == sizeof bits, "NV2A uses float32");
    std::memcpy(&bits, &value, sizeof bits);
    return (bits & 0x7FFFFFFFu) <= kLimitBits;
}
bool vertex_values_bounded(const float* values, size_t count) {
    bool bounded = true;
    for (size_t i = 0; i < count; ++i) bounded &= vertex_value_bounded(values[i]); // no early exit: no branch per value
    return bounded;
}

bool glsl_vertex_data_supported(const VertexGlsl& program, const float (&constants)[192][4],
                                const VertexIn& inputs, std::string& reason) {
    reason.clear();
    // Vita's default FPSCR.FZ turns comparison-based fpclassify into a zero
    // test for denormals (actual M16 probe). Classify the float32 bits, even
    // before a native guest thread has installed M15's floating-point state.
    constexpr uint32_t kLargestMagnitude = 0x5E800000u; // 2^62, preliminary M16-D3 data gate
    const auto magnitude = [](float value) {
        uint32_t bits = 0;
        static_assert(sizeof value == sizeof bits, "NV2A uses float32");
        static_assert(std::numeric_limits<float>::is_iec559, "NV2A needs IEEE-754 float32");
        std::memcpy(&bits, &value, sizeof bits);
        return bits & 0x7FFFFFFFu;
    };
    const auto exceptional = [&magnitude](float value) {
        const auto bits = magnitude(value);
        return bits >= 0x7F800000u || (bits != 0 && bits < 0x00800000u);
    };
    for (const auto input : program.inputs) {
        if (input >= 16) { reason = "invalid vertex input binding"; return false; }
        for (float value : inputs.v[input])
            if (exceptional(value)) { reason = "exceptional vertex input requires CPU fallback"; return false; }
        for (float value : inputs.v[input])
            if (magnitude(value) > kLargestMagnitude) { reason = "vertex input magnitude requires CPU fallback"; return false; }
    }
    for (const auto slot : program.constants) {
        if (slot >= 192) { reason = "invalid vertex constant binding"; return false; }
        for (float value : constants[slot])
            if (exceptional(value)) { reason = "exceptional vertex constant requires CPU fallback"; return false; }
        for (float value : constants[slot])
            if (magnitude(value) > kLargestMagnitude) { reason = "vertex constant magnitude requires CPU fallback"; return false; }
    }
    return true;
}

namespace {
enum class Dialect { Glsl, Cg };
const char* vector_type(Dialect dialect) { return dialect == Dialect::Cg ? "float4" : "vec4"; }
// Native Cg's NaN test (spec M17-D9 "Parallel mode"): a NaN's bits with the sign cleared, read as an integer, exceed an
// infinity's (exponent all ones, mantissa nonzero). A float comparison of a value with itself cannot be used on the
// SGX: psp2cgc writes `x != x` as `x - x != 0` in a select and as `cmp.ne.f32 x, x` in a branch, and `x == x` as
// `cmp.eq.f32 x, x`, and the devkit fixtures (apps/gxm_smoke nv2a_vertex_checks.cpp, 2026-10-18: RCC of signed zeros,
// colours of infinities, in both lowerings) showed all three take an infinity for a NaN, as an infinity minus itself is
// a NaN. psp2cgc compiles this to and.u32 and cmp.gt.i32, which have no such case and no branch.
constexpr const char* kCgNanTest = R"(bool nv_isnan(float value) {
    return (floatToRawIntBits(value) & 0x7fffffff) > 0x7f800000;
}
)";
bool identifier_char(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}
// The GLSL helper templates test NaN as `x != x`, which the GLES2 path keeps byte for byte; in native Cg each of those
// self-comparisons becomes nv_isnan(x) (kCgNanTest). The names are the helpers' own (kArithmeticHelpers, kLogHelper,
// kColourHelpers).
std::string cg_nan_tests(std::string text) {
    for (const char* name : {"left", "right", "reciprocal", "magnitude", "value"}) {
        const std::string test = std::string(name) + " != " + name;
        const std::string call = std::string("nv_isnan(") + name + ")";
        size_t at = text.find(test);
        while (at != std::string::npos) {
            const size_t end = at + test.size();
            const bool whole = (at == 0 || !identifier_char(text[at - 1])) &&
                               (end == text.size() || !identifier_char(text[end]));
            if (whole) text.replace(at, test.size(), call);
            at = text.find(test, at + (whole ? call.size() : 1));
        }
    }
    return text;
}
// Fixed helper templates share arithmetic, not a generated GLSL translation.
// Only the vector type and the NaN test differ. GLSL templates are appended
// byte-for-byte to retain qualified cache identities; native Cg uses its
// actual float4 type and nv_isnan.
void append_template(std::string& code, const char* text, Dialect dialect) {
    if (dialect == Dialect::Glsl) { code += text; return; }
    const std::string helper = cg_nan_tests(text);
    size_t first = 0;
    for (size_t at = helper.find("vec4"); at != std::string::npos; at = helper.find("vec4",first)) {
        code.append(helper,first,at-first); code += "float4"; first = at+4;
    }
    code.append(helper,first,std::string::npos);
}
constexpr char kComponents[] = "xyzw";
std::string reg_name(unsigned index) { return index == 12 ? "nv_pos" : "nv_r" + std::to_string(index); }
const char* output_name(Output output) {
    switch (output) {
    case Output::Pos: return "nv_pos";
    case Output::D0: return "nv_d0";
    case Output::D1: return "nv_d1";
    case Output::Fog: return "nv_fog";
    case Output::Pts: return "nv_pts";
    case Output::B0: return "nv_b0";
    case Output::B1: return "nv_b1";
    case Output::T0: return "nv_uv0";
    case Output::T1: return "nv_uv1";
    case Output::T2: return "nv_uv2";
    case Output::T3: return "nv_uv3";
    case Output::None: return "";
    }
    return "";
}

struct Bindings {
    std::array<bool, 16> inputs{};
    std::array<bool, 192> constants{};
    bool relative_constants = false;
};

bool add_source(const Source& source, const Instruction& ins, const VertexGpuLimits& limits,
                Bindings& bindings, std::string& reason) {
    for (const auto component : source.swizzle)
        if (component > 3) { reason = "invalid vertex source"; return false; }
    switch (source.type) {
    case RegType::Temp:
        if (source.index < 13) return true;
        break;
    case RegType::Input:
        if (ins.input_index >= 16) break;
        if (limits.declared_inputs & (1u << ins.input_index)) bindings.inputs[ins.input_index] = true;
        return true;
    case RegType::Constant:
        if (ins.constant_index < -96 || ins.constant_index > 95) break;
        if (ins.relative) {
            if (!limits.relative_constants) { reason = "relative vertex constants require CPU fallback"; return false; }
            bindings.relative_constants = true;
            bindings.constants.fill(true); // a0 can reach every guest slot (facts section 4)
        }
        bindings.constants[size_t(ins.constant_index + 96)] = true;
        return true;
    }
    reason = "invalid vertex source";
    return false;
}

// Native Cg of a bounded relative-addressed program (spec M17-D6): the constant buffer is padded with a zero float4
// before c[-96] and after c[95], 194 rows, so nv_constants[K + 1] is guest register K and a relative read outside
// c[-96..95] lands on a zero row once its index is clamped to the buffer (kPaddedConstantHelper). The strict Cg, the
// GLSL and the M16 diagnostic bank (cg_constant_buffer false) keep the 192-entry array.
bool padded_constants(const VertexGpuLimits& limits, bool relative_constants, Dialect dialect) {
    return dialect == Dialect::Cg && limits.cg_constant_buffer && limits.arithmetic != VertexArithmetic::Strict &&
           relative_constants;
}

// Spec M27-D2: the native lowering's relative reads. a0 is clamped once at each ARL to [-lowest row, 193 - highest
// row] of the padded buffer's rows the program reads relatively, so every read `nv_constants[nv_a0i + row]` stays in
// the buffer without a clamp of its own, and an a0 for which every read lands on a register (or a zero row) is
// unchanged. `rows` is false when the program makes no relative read.
struct NativeIndex {
    bool rows = false;
    int lowest = 0, highest = 0;
    float clamp_low() const { return -float(lowest); }
    float clamp_high() const { return 193.0f - float(highest); }
    int initial() const { return std::min(std::max(0, -lowest), 193 - highest); }   // a0 starts at 0
};

std::string source_expr(const Source& source, const Instruction& ins, const VertexGpuLimits& limits,
                        bool relative_constants, Dialect dialect) {
    const bool padded = padded_constants(limits, relative_constants, dialect);
    std::string result;
    switch (source.type) {
    case RegType::Temp: result = reg_name(source.index); break;
    case RegType::Input:
        result = (limits.declared_inputs & (1u << ins.input_index)) ?
                 "nv_input_" + std::to_string(ins.input_index) : std::string(vector_type(dialect))+"(0.0)";
        break;
    case RegType::Constant: {
        // A padded buffer holds register K at row K + 1 (padded_constants); the +1 is folded into the literal.
        const int row = ins.constant_index + 96 + (padded ? 1 : 0);
        if (ins.relative && limits.arithmetic == VertexArithmetic::Native)
            result = "nv_constants[nv_a0i + " + std::to_string(row) + "]";   // a0 clamped at its ARL (NativeIndex)
        else if (ins.relative && limits.arithmetic == VertexArithmetic::Bounded)
            result = "nv_constant_bounded(nv_a0f + " + std::to_string(row) + ".0)";
        else if (ins.relative)
            result = "nv_constant_at(nv_a0 + " + std::to_string(ins.constant_index + 96) + ")";
        else if (relative_constants)
            result = "nv_constants[" + std::to_string(row) + "]";
        else result = "nv_constant_" + std::to_string(ins.constant_index + 96);
        break;
    }
    }
    result += ".";
    for (const auto component : source.swizzle) result += kComponents[component];
    return source.negate ? "-(" + result + ")" : result;
}

void write_masked(std::string& code, const std::string& destination, const std::string& value, uint8_t mask) {
    for (int lane = 0; lane < 4; ++lane)
        if (mask & (8 >> lane))
            code += destination + "." + kComponents[lane] + " = " + value + "." + kComponents[lane] + ";\n";
}

// How many products and sums each lowering emitted (VertexGpuSource counts).
struct OperationCounts {
    size_t bounded = 0, strict = 0;
};

// Strict MAC arithmetic: every product and sum through nv_mul/nv_add. This
// emission is the production source identity; keep its text unchanged.
void emit_mac(std::string& code, MacOp op, Dialect dialect, OperationCounts& counts) {
    switch (op) {   // products plus sums, all lanes emitted
    case MacOp::Mul: case MacOp::Add: counts.strict += 4; break;
    case MacOp::Mad: counts.strict += 8; break;
    case MacOp::Dp3: counts.strict += 5; break;
    case MacOp::Dph: counts.strict += 6; break;
    case MacOp::Dp4: counts.strict += 7; break;
    case MacOp::Dst: counts.strict += 1; break;
    default: break;
    }
    if (op == MacOp::Mov) { code += "nv_mac = nv_a;\n"; return; }
    if (op == MacOp::Arl) {
        // Facts §4: floor, NaN -> -1000, clamp before integer conversion.
        code += "float nv_floor = floor(nv_a.x);\n"
                "nv_a0 = !(nv_floor >= -1000.0) ? -1000 : int(min(nv_floor, 1000.0));\n";
        return;
    }
    if (op == MacOp::Dst) {
        code += std::string("nv_mac = ")+vector_type(dialect)+"(1.0, nv_mul(nv_a.y, nv_b.y), nv_a.z, nv_b.w);\n";
        return;
    }
    if (op == MacOp::Dp3 || op == MacOp::Dp4 || op == MacOp::Dph) {
        // Facts §4: left-to-right products/sums, never GLSL dot's unspecified grouping.
        code += "float nv_dot = nv_mul(nv_a.x, nv_b.x);\n";
        const int count = op == MacOp::Dp4 ? 4 : 3;
        for (int lane = 1; lane < count; ++lane)
            code += std::string("nv_dot = nv_add(nv_dot, nv_mul(nv_a.") + kComponents[lane] + ", nv_b." + kComponents[lane] + "));\n";
        if (op == MacOp::Dph) code += "nv_dot = nv_add(nv_dot, nv_b.w);\n";
        code += std::string("nv_mac = ")+vector_type(dialect)+"(nv_dot);\n";
        return;
    }
    for (int lane = 0; lane < 4; ++lane) {
        const std::string suffix = std::string(".") + kComponents[lane];
        const std::string a = "nv_a" + suffix, b = "nv_b" + suffix, c = "nv_c" + suffix;
        std::string value;
        switch (op) {
        case MacOp::Mul: value = "nv_mul(" + a + ", " + b + ")"; break;
        case MacOp::Add: value = "nv_add(" + a + ", " + c + ")"; break;
        case MacOp::Mad: value = "nv_add(nv_mul(" + a + ", " + b + "), " + c + ")"; break;
        case MacOp::Min: value = b + " < " + a + " ? " + b + " : " + a; break;
        case MacOp::Max: value = a + " < " + b + " ? " + b + " : " + a; break;
        case MacOp::Slt: value = a + " < " + b + " ? 1.0 : 0.0"; break;
        case MacOp::Sge: value = a + " >= " + b + " ? 1.0 : 0.0"; break;
        default: continue;
        }
        code += "nv_mac" + suffix + " = " + value + ";\n";
    }
}

// M16 bounded arithmetic (gpu_vertex.h VertexArithmetic). For each register
// lane, what bounded bindings prove: Finite with |x| <= 2^exponent, NoNaN
// (finite or an infinity, never NaN), or Any. Inputs and constants, relative
// reads included (an out-of-range read is zero, facts section 4), are
// Finite(kBoundedBindingExponent); r0-r11 and r12 = oPos start Finite(0).
struct Bound {
    enum Kind : uint8_t { Finite, NoNaN, Any };
    Kind kind = Finite;
    int exponent = 0;
};
// |x| <= 2^127 < FLT_MAX: rounding a result within this bound cannot reach
// infinity (round-to-nearest is monotone and 2^127 is representable).
constexpr int kLargestFiniteExponent = 127;
Bound finite_bound(int exponent) {
    return exponent <= kLargestFiniteExponent ? Bound{Bound::Finite, exponent} : Bound{Bound::NoNaN, 0};
}
bool finite(Bound bound) { return bound.kind == Bound::Finite; }
bool any(Bound a, Bound b) { return a.kind == Bound::Any || b.kind == Bound::Any; }
// |a * b| <= 2^(ea + eb). Finite operands never give NaN; the strict product of
// an infinity and zero is zero (facts section 4), so NaN needs a NaN operand.
Bound product_bound(Bound a, Bound b) {
    if (finite(a) && finite(b)) return finite_bound(a.exponent + b.exponent);
    return {any(a, b) ? Bound::Any : Bound::NoNaN, 0};
}
// |a + b| <= 2^(max + 1). A finite operand cannot cancel an infinity, so the
// sum stays NaN-free; two possible infinities may be opposite (NaN).
Bound sum_bound(Bound a, Bound b) {
    if (finite(a) && finite(b)) return finite_bound(std::max(a.exponent, b.exponent) + 1);
    if (any(a, b) || (!finite(a) && !finite(b))) return {Bound::Any, 0};
    return {Bound::NoNaN, 0};
}
// MIN/MAX return one operand (MOV copies one).
Bound either_bound(Bound a, Bound b) {
    if (finite(a) && finite(b)) return {Bound::Finite, std::max(a.exponent, b.exponent)};
    return {any(a, b) ? Bound::Any : Bound::NoNaN, 0};
}
using Bound4 = std::array<Bound, 4>;

struct BoundTracker {
    std::array<Bound4, 13> temps{};   // r0-r12; r12 aliases oPos (facts section 4)
    std::array<Bound4, 4> colours{};  // oD0, oD1, oB0, oB1, which start (0, 0, 0, 1)
    static int colour_index(Output output) {
        switch (output) {
        case Output::D0: return 0;
        case Output::D1: return 1;
        case Output::B0: return 2;
        case Output::B1: return 3;
        default: return -1;
        }
    }
    bool colour_may_be_nan(Output output) const {
        for (const auto& lane : colours[size_t(colour_index(output))])
            if (lane.kind == Bound::Any) return true;
        return false;
    }
    Bound lane(const Source& source, unsigned lane) const {
        if (source.type == RegType::Temp) return temps[source.index][source.swizzle[lane]];
        return {Bound::Finite, kBoundedBindingExponent}; // negation keeps the magnitude
    }
    void write(unsigned index, const Bound4& value, uint8_t mask) {
        for (unsigned lane = 0; lane < 4; ++lane)
            if (mask & (8 >> lane)) temps[index][lane] = value[lane];
    }
};

// Native operations are exact only for the operands described above. A
// product of finite factors is nv_mulf: IEEE multiplication, then +0 for a
// zero result. That equals nv_mul whenever neither factor is infinite or NaN,
// except for the sign of a nonzero product that underflows to zero, where the
// GPU's flush-to-zero already departs from the float32 reference (M16-D3).
// A sum with a finite operand is native: NaN only from a NaN operand (same
// NaN class as nv_add) and no opposite infinities. Values are GLSL text.
struct Term { std::string text; Bound bound; };
Term product(const Term& left, const Term& right, OperationCounts& counts) {
    const bool native = finite(left.bound) && finite(right.bound);
    ++(native ? counts.bounded : counts.strict);
    return {std::string(native ? "nv_mulf(" : "nv_mul(") + left.text + ", " + right.text + ")",
            product_bound(left.bound, right.bound)};
}
Term sum(const Term& left, const Term& right, OperationCounts& counts) {
    const bool native = finite(left.bound) || finite(right.bound);
    ++(native ? counts.bounded : counts.strict);
    return {native ? left.text + " + " + right.text : "nv_add(" + left.text + ", " + right.text + ")",
            sum_bound(left.bound, right.bound)};
}

// Bounded MAC arithmetic. Only the lanes some destination reads are computed
// (`needed`, NV2A mask order); other nv_mac lanes keep their zero and are
// never read. Returns each lane's bound.
Bound4 emit_mac_bounded(std::string& code, const Instruction& ins, const BoundTracker& tracker,
                        uint8_t needed, Dialect dialect, bool padded, const NativeIndex* native,
                        OperationCounts& counts) {
    const auto operand = [&](const char* name, const Source& source, unsigned lane) {
        return Term{std::string(name) + "." + kComponents[lane], tracker.lane(source, lane)};
    };
    Bound4 result{};
    switch (ins.mac) {
    case MacOp::Mov:
        code += "nv_mac = nv_a;\n";
        for (unsigned lane = 0; lane < 4; ++lane) result[lane] = tracker.lane(ins.a, lane);
        return result;
    case MacOp::Arl:
        // Facts section 4: floor, NaN -> -1000, clamp to +/-1000, into the
        // float a0 of bounded programs. Without NaN the clamp alone is exact
        // (floor of an infinity clamps to +/-1000) and compiles without a branch.
        if (tracker.lane(ins.a, 0).kind == Bound::Any && dialect == Dialect::Cg)
            // Native Cg is branch-free (M17-D9): psp2cgc branches around the select's min() arm, so it is computed first.
            code += "float nv_floor = floor(nv_a.x);\n"
                    "float nv_floor_clamped = min(nv_floor, 1000.0);\n"
                    "nv_a0f = !(nv_floor >= -1000.0) ? -1000.0 : nv_floor_clamped;\n";
        else if (tracker.lane(ins.a, 0).kind == Bound::Any)
            code += "float nv_floor = floor(nv_a.x);\n"
                    "nv_a0f = !(nv_floor >= -1000.0) ? -1000.0 : min(nv_floor, 1000.0);\n";
        // With a padded buffer (padded_constants) the clamp to +/-1000 changes no read: a0 is only an index, and every
        // a0 + K outside c[-96..95] reads a zero row whether a0 was clamped or not. An infinite a0 clamps to an end
        // row, and a0 + K + 1 rounded for |a0| >= 2^24 is still outside [1, 192]. A NaN keeps its -1000 above.
        else if (padded) code += "nv_a0f = floor(nv_a.x);\n";
        else code += "nv_a0f = clamp(floor(nv_a.x), -1000.0, 1000.0);\n";
        if (native && native->rows) {
            char clamp[96];
            std::snprintf(clamp, sizeof clamp, "nv_a0i = int(clamp(nv_a0f, %.1f, %.1f));\n", native->clamp_low(),
                          native->clamp_high());
            code += clamp;
        }
        return result;
    case MacOp::Dst: {
        const auto y = product(operand("nv_a", ins.a, 1), operand("nv_b", ins.b, 1), counts);
        code += std::string("nv_mac = ") + vector_type(dialect) + "(1.0, " + y.text + ", nv_a.z, nv_b.w);\n";
        return {{{Bound::Finite, 0}, y.bound, tracker.lane(ins.a, 2), tracker.lane(ins.b, 3)}};
    }
    case MacOp::Dp3: case MacOp::Dp4: case MacOp::Dph: {
        if (!needed) return result;
        // Facts section 4: left-to-right products and sums, never GLSL dot().
        const unsigned count = ins.mac == MacOp::Dp4 ? 4 : 3;
        // Native Cg: when every product is native, the products are one nv_mulf4 (the USSE multiplies four lanes in one
        // instruction) and the sums stay scalar, in the same order. A DP3's or DPH's fourth product is unused.
        bool vector_products = dialect == Dialect::Cg;
        for (unsigned lane = 0; lane < count; ++lane)
            vector_products = vector_products && finite(tracker.lane(ins.a, lane)) && finite(tracker.lane(ins.b, lane));
        // Native (spec M27-D2): such a dot product is the USSE's dot(). The bounds and counts below are worked out as
        // for the scalar sums, whose text is then dropped.
        const bool hardware_dot = native && vector_products;
        const size_t scalar_start = code.size();
        if (vector_products) code += "float4 nv_prod = nv_mulf4(nv_a, nv_b);\n";
        const auto lane_product = [&](unsigned lane) {
            Term term = product(operand("nv_a", ins.a, lane), operand("nv_b", ins.b, lane), counts);
            if (vector_products) term.text = std::string("nv_prod.") + kComponents[lane];
            return term;
        };
        Term dot = lane_product(0);
        // At most four addends of magnitude <= 2^largest sum to <= 2^(largest + 2),
        // tighter than chaining sum_bound's +1 per addition.
        bool all_finite = finite(dot.bound);
        int largest = dot.bound.exponent;
        code += "float nv_dot = " + dot.text + ";\n";
        dot.text = "nv_dot";
        for (unsigned lane = 1; lane <= count; ++lane) {
            Term addend;
            if (lane < count) addend = lane_product(lane);
            else if (ins.mac == MacOp::Dph) addend = operand("nv_b", ins.b, 3);
            else break;
            all_finite = all_finite && finite(addend.bound);
            largest = std::max(largest, addend.bound.exponent);
            dot = sum(dot, addend, counts);
            code += "nv_dot = " + dot.text + ";\n";
            dot.text = "nv_dot";
        }
        if (hardware_dot) {
            code.resize(scalar_start);
            const char* lanes = count == 4 ? "" : ".xyz";
            code += std::string("float nv_dot = dot(nv_a") + lanes + ", nv_b" + lanes + ")" +
                    (ins.mac == MacOp::Dph ? " + nv_b.w" : "") + ";\n";
        }
        code += std::string("nv_mac = ") + vector_type(dialect) + "(nv_dot);\n";
        result.fill(all_finite ? finite_bound(largest + 2) : dot.bound);
        return result;
    }
    default: break;
    }
    // Native Cg: the MUL or MAD lanes whose product and sum are native are one vector expression, nv_mulf4 then the
    // vector add, written to those lanes; each lane is the same product, select and sum as the scalar text. Lanes that
    // keep a strict helper stay scalar (a vector nv_mul trips psp2cgc internal error D0409 on some game programs).
    if (dialect == Dialect::Cg && (ins.mac == MacOp::Mul || ins.mac == MacOp::Mad)) {
        std::string lanes;
        for (unsigned lane = 0; lane < 4; ++lane) {
            if (!(needed & (8 >> lane))) continue;
            const Bound a = tracker.lane(ins.a, lane), b = tracker.lane(ins.b, lane), c = tracker.lane(ins.c, lane);
            const bool native_product = finite(a) && finite(b);
            const bool native_sum = ins.mac == MacOp::Mul || finite(product_bound(a, b)) || finite(c);
            if (native_product && native_sum) lanes += kComponents[lane];
        }
        if (lanes.size() >= 2) {
            code += "nv_mac." + lanes + " = " +
                    (ins.mac == MacOp::Mul ? std::string("nv_mulf4(nv_a, nv_b).") : "(nv_mulf4(nv_a, nv_b) + nv_c).") +
                    lanes + ";\n";
            for (const char component : lanes) {
                const unsigned lane = unsigned(std::string(kComponents).find(component));
                const auto a = operand("nv_a", ins.a, lane), b = operand("nv_b", ins.b, lane), c = operand("nv_c", ins.c, lane);
                result[lane] = ins.mac == MacOp::Mul ? product(a, b, counts).bound
                                                     : sum(product(a, b, counts), c, counts).bound;
                needed = uint8_t(needed & ~(8 >> lane));   // done: the loop below emits the other lanes
            }
        }
    }
    for (unsigned lane = 0; lane < 4; ++lane) {
        if (!(needed & (8 >> lane))) continue;
        const auto a = operand("nv_a", ins.a, lane), b = operand("nv_b", ins.b, lane), c = operand("nv_c", ins.c, lane);
        Term value;
        switch (ins.mac) {
        case MacOp::Mul: value = product(a, b, counts); break;
        case MacOp::Add: value = sum(a, c, counts); break;
        case MacOp::Mad: value = sum(product(a, b, counts), c, counts); break;
        // Exact selects and comparisons: the same text as the strict lowering.
        case MacOp::Min: value = {b.text + " < " + a.text + " ? " + b.text + " : " + a.text, either_bound(a.bound, b.bound)}; break;
        case MacOp::Max: value = {a.text + " < " + b.text + " ? " + b.text + " : " + a.text, either_bound(a.bound, b.bound)}; break;
        case MacOp::Slt: value = {a.text + " < " + b.text + " ? 1.0 : 0.0", {Bound::Finite, 0}}; break;
        case MacOp::Sge: value = {a.text + " >= " + b.text + " ? 1.0 : 0.0", {Bound::Finite, 0}}; break;
        default: continue;
        }
        code += std::string("nv_mac.") + kComponents[lane] + " = " + value.text + ";\n";
        result[lane] = value.bound;
    }
    return result;
}

// ILU results: MOV copies; RCC is finite (clamped to 2^64) unless its operand
// is NaN; RCP and RSQ reach infinity at zero; EXP, LOG and LIT stay Any.
Bound4 ilu_bounds(const Instruction& ins, const BoundTracker& tracker) {
    Bound4 result{};
    const Bound x = tracker.lane(ins.c, 0);
    switch (ins.ilu) {
    case IluOp::Mov:
        for (unsigned lane = 0; lane < 4; ++lane) result[lane] = tracker.lane(ins.c, lane);
        break;
    case IluOp::Rcc: result.fill(x.kind == Bound::Any ? Bound{Bound::Any, 0} : Bound{Bound::Finite, 64}); break;
    case IluOp::Rcp: case IluOp::Rsq: result.fill({x.kind == Bound::Any ? Bound::Any : Bound::NoNaN, 0}); break;
    default: result.fill({Bound::Any, 0}); break;
    }
    return result;
}

void emit_instruction(std::string& code, const Instruction& ins, const VertexGpuLimits& limits,
                      bool relative_constants, Dialect dialect, OperationCounts& counts,
                      BoundTracker* tracker, const NativeIndex* native) {
    const bool mac = ins.mac != MacOp::Nop, ilu = ins.ilu != IluOp::Nop;
    append_template(code,"{\nvec4 nv_mac = vec4(0.0);\nvec4 nv_ilu = vec4(0.0);\n",dialect);
    // Facts §4 dual issue: snapshot all used sources before either destination.
    if (mac) code += std::string(vector_type(dialect))+" nv_a = " + source_expr(ins.a, ins, limits, relative_constants,dialect) + ";\n";
    if (detail::mac_reads_b(ins.mac)) code += std::string(vector_type(dialect))+" nv_b = " + source_expr(ins.b, ins, limits, relative_constants,dialect) + ";\n";
    if (ilu || detail::mac_reads_c(ins.mac)) code += std::string(vector_type(dialect))+" nv_c = " + source_expr(ins.c, ins, limits, relative_constants,dialect) + ";\n";
    const bool mac_written = mac && ins.mac != MacOp::Arl && !(ilu && ins.mac_temp == 1);
    Bound4 mac_bounds{}, ilu_values{};
    if (mac && tracker) {
        // Lanes a destination reads: the temp mask, and the output mask (oFog
        // takes x whatever its mask, facts section 4 "oFog writes").
        uint8_t needed = mac_written ? ins.mac_temp_mask : 0;
        if (ins.output != Output::None && !ins.output_from_ilu)
            needed |= ins.output == Output::Fog ? 8 : ins.output_mask;
        mac_bounds = emit_mac_bounded(code, ins, *tracker, needed, dialect,
                                      padded_constants(limits, relative_constants, dialect), native, counts);
    } else if (mac) {
        emit_mac(code, ins.mac, dialect, counts);
    }
    if (tracker) ilu_values = ilu_bounds(ins, *tracker); // sources are read before any write
    switch (ins.ilu) {
    case IluOp::Mov: code += "nv_ilu = nv_c;\n"; break;
    case IluOp::Rcp: append_template(code,"nv_ilu = vec4(nv_rcp(nv_c.x));\n",dialect); break;
    case IluOp::Rcc:
        // Native Cg of the bounded lowering: an operand the bounds prove is not a NaN gives a reciprocal that is not a
        // NaN, so nv_rcc's last select (NaN passes through) can never be taken; nv_rcc_not_nan leaves it out.
        if (tracker && dialect == Dialect::Cg && tracker->lane(ins.c, 0).kind != Bound::Any)
            code += "nv_ilu = float4(nv_rcc_not_nan(nv_c.x));\n";
        else append_template(code,"nv_ilu = vec4(nv_rcc(nv_c.x));\n",dialect);
        break;
    case IluOp::Rsq: append_template(code,"nv_ilu = vec4(nv_rsq(nv_c.x));\n",dialect); break;
    case IluOp::Exp: code += "nv_ilu = nv_exp(nv_c.x);\n"; break;
    case IluOp::Log: code += "nv_ilu = nv_log(nv_c.x);\n"; break;
    case IluOp::Lit: code += "nv_ilu = nv_lit(nv_c);\n"; break;
    default: break;
    }
    // ILU first; paired MAC-to-r1 is dropped, and r12 aliases oPos.
    if (ilu) write_masked(code, reg_name(mac ? 1 : ins.mac_temp), "nv_ilu", ins.ilu_temp_mask);
    if (mac_written)
        write_masked(code, reg_name(ins.mac_temp), "nv_mac", ins.mac_temp_mask);
    if (tracker) {
        // Same order as the writes above; an oPos write is also r12.
        if (ilu) tracker->write(mac ? 1 : ins.mac_temp, ilu_values, ins.ilu_temp_mask);
        if (mac_written) tracker->write(ins.mac_temp, mac_bounds, ins.mac_temp_mask);
        const auto& output_bounds = ins.output_from_ilu ? ilu_values : mac_bounds;
        if (ins.output == Output::Pos) tracker->write(12, output_bounds, ins.output_mask);
        if (const int colour = BoundTracker::colour_index(ins.output); colour >= 0)
            for (unsigned lane = 0; lane < 4; ++lane)
                if (ins.output_mask & (8 >> lane)) tracker->colours[size_t(colour)][lane] = output_bounds[lane];
    }
    if (ins.output != Output::None) {
        const std::string value = ins.output_from_ilu ? "nv_ilu" : "nv_mac";
        if (ins.output == Output::Fog) code += "nv_fog = " + value + ".x;\n";
        else write_masked(code, output_name(ins.output), value, ins.output_mask);
    }
    code += "}\n";
}

// Scalar selects preserve NV2A's zero multiplication and operand-order NaN
// rules (facts §4). Actual driver checks must validate the compiler profile;
// this source alone does not promise exceptional arithmetic on a GPU.
constexpr const char* kArithmeticHelpers = R"(
uniform vec4 nv_special;
float nv_add(float left, float right) {
    if (left != left) return left;
    if (right != right) return right;
    // NV2A facts section 4: opposite infinities produce NaN. ES compilers
    // can fold x + -x to zero; an uploaded NaN keeps this result explicit.
    if ((left > nv_special.w && right < -nv_special.w) ||
        (right > nv_special.w && left < -nv_special.w)) return nv_special.x;
    return left + right;
}
float nv_mul(float left, float right) {
    return left == 0.0 || right == 0.0 ? 0.0 : left * right;
}
float nv_rcp(float value) {
    float reciprocal = 1.0 / value;
    // ES division by zero need not yield infinity. Retain the reciprocal's
    // sign (including -0 input) but supply explicit NV2A infinity values.
    return value == 0.0 ? (reciprocal < 0.0 ? nv_special.z : nv_special.y) : reciprocal;
}
float nv_rcc(float value) {
    float reciprocal = nv_rcp(value);
    if (reciprocal != reciprocal) return reciprocal;
    bool positive = reciprocal > 0.0 || (reciprocal == 0.0 && 1.0 / reciprocal > 0.0);
    return positive ? min(max(reciprocal, 5.42101086242752217e-20), 18446744073709551616.0)
                    : min(max(reciprocal, -18446744073709551616.0), -5.42101086242752217e-20);
}
float nv_rsq(float value) {
    float root = sqrt(abs(value));
    return nv_rcp(root);
}
)";
// Bounded programs only (VertexArithmetic::Bounded): a product of finite
// factors. A zero result becomes +0 (facts section 4 zero rule). The select
// also keeps every product a separately rounded value: psp2cgc turns a plain
// mul-add chain into dot.f32 or mad.f32 even at -bestprecision, as it cannot
// through nv_mul's select (M16 GPU vertex-cost note).
constexpr const char* kBoundedHelper = R"(float nv_mulf(float left, float right) {
    float product = left * right;
    return product == 0.0 ? 0.0 : product;
}
)";
// Native Cg only: nv_mulf on four lanes at once, lane for lane the same product and zero select (the comparison and
// the select are per component). The USSE multiplies a float4 in one instruction where four scalar calls issue one or
// two lanes at a time (SDK USSE tutorial).
constexpr const char* kBoundedVectorHelper = R"(float4 nv_mulf4(float4 left, float4 right) {
    float4 product = left * right;
    return product == 0.0 ? float4(0.0) : product;
}
)";
// Native programs (spec M27-D2): the same products without the zero select, so psp2cgc may fuse a product into a MAD or
// a DOT, and a zero product keeps the sign IEEE gives it.
constexpr const char* kNativeHelper = R"(float nv_mulf(float left, float right) {
    return left * right;
}
)";
constexpr const char* kNativeVectorHelper = R"(float4 nv_mulf4(float4 left, float4 right) {
    return left * right;
}
)";
// Bounded programs with relative constants: nv_constant_at without branches.
// nv_index is a0.x + offset as an integer-valued float. The clamp keeps the
// load inside the array; |index - 95.5| < 96 holds exactly for 0..191, and the
// select gives zero outside c[-96..95] (facts section 4). psp2cgc turns
// nv_constant_at's integer selects into two branches per read.
constexpr const char* kBoundedConstantHelper = R"(vec4 nv_constant_bounded(float nv_index) {
    vec4 value = nv_constants[int(clamp(nv_index, 0.0, 191.0))];
    return abs(nv_index - 95.5) < 96.0 ? value : vec4(0.0);
}
)";
// The same read from the padded buffer of native Cg (padded_constants): nv_index is a0.x + K + 1, an integer-valued
// float. Rows 1..192 are c[-96..95] and rows 0 and 193 are zero, so the clamp alone gives what nv_constant_at gives for
// every index: an index in [1, 192] reads its register, any other reads float4(0.0) (facts section 4). The validity
// select and its compares are gone (psp2shaderperf: about 15 instructions per distinct relative read before).
constexpr const char* kPaddedConstantHelper = R"(float4 nv_constant_bounded(float nv_index) {
    return nv_constants[int(clamp(nv_index, 0.0, 193.0))];
}
)";
// Keep these helpers out of programs that do not use their operations. Besides
// avoiding compile work, this preserves ordinary programs' prior source/cache
// identity when extending the decoded instruction set (M16 vertex-op note).
constexpr const char* kExpHelper = R"(vec4 nv_exp(float value) {
    float exponential = exp2(value);
    if (exponential == 0.0 || exponential > 3.4028234663852886e38)
        return vec4(exponential, 0.0, exponential, 1.0);
    float integer = floor(value);
    return vec4(exp2(integer), value - integer, exponential, 1.0);
}
)";
constexpr const char* kLogHelper = R"(vec4 nv_log(float value) {
    float magnitude = abs(value);
    if (magnitude == 0.0) {
        float negative_inf = -1.0 / magnitude;
        return vec4(negative_inf, 1.0, negative_inf, 1.0);
    }
    if (magnitude > 3.4028234663852886e38) return vec4(magnitude, 1.0, magnitude, 1.0);
    if (magnitude != magnitude) return vec4(magnitude, magnitude, magnitude, 1.0);
    float logarithm = log2(magnitude);
    float exponent = floor(logarithm);
    float mantissa = magnitude / exp2(exponent);
    // M16 vertex-op facts: log2 approximation near powers of two must not
    // choose a neighbouring exact exponent/mantissa decomposition.
    if (mantissa < 1.0) { exponent -= 1.0; mantissa *= 2.0; }
    else if (mantissa >= 2.0) { exponent += 1.0; mantissa *= 0.5; }
    return vec4(exponent, mantissa, logarithm, 1.0);
}
)";
constexpr const char* kLitHelper = R"(vec4 nv_lit(vec4 value) {
    float diffuse = value.x < 0.0 ? 0.0 : value.x;
    float base = value.y < 0.0 ? 0.0 : value.y;
    float power = value.w;
    if (power < -127.99609375) power = -127.99609375;
    else if (power > 127.99609375) power = 127.99609375;
    float specular = 0.0;
    if (diffuse > 0.0) {
        // Avoid GLSL's undefined log2(0) while retaining NV2A power-zero.
        if (power == 0.0) specular = 1.0;
        else if (base == 0.0) specular = power > 0.0 ? 0.0 : 1.0 / base;
        else specular = exp2(nv_mul(power, log2(base)));
    }
    return vec4(1.0, diffuse, specular, 1.0);
}
)";
constexpr const char* kColourHelpers = R"(float nv_colour(float value) {
    return value != value ? 1.0 : min(max(value, 0.0), 1.0);
}
vec4 nv_colour4(vec4 value) {
    return vec4(nv_colour(value.x), nv_colour(value.y), nv_colour(value.z), nv_colour(value.w));
}
)";

// Native Cg, bounded lowering only (spec M17-D9 "Parallel mode"): the same functions as the helpers above with no
// branch, for every input. A program with a data-dependent branch runs in psp2cgc's per-instance mode, which the bank
// builder refuses for a bounded program (tools/gxmbank verify). Two rules keep psp2cgc from branching:
//   - No `if`, early `return` or loop. Each case is a value, and the cases are chosen by selects, in the order the
//     strict function tests them (the last select is the first test), except in nv_add and nv_mul (below).
//   - A select between two plain values, never one whose arm is an expression: psp2cgc compiles `c ? min(max(x, a), b) :
//     ...` to a `br` around the arm, and `c ? x : y` to a predicated move. Each arm is computed into a local first.
//   - NaN is tested with nv_isnan (kCgNanTest), an integer compare of the bits, never by comparing a float with
//     itself: the SGX takes an infinity for a NaN in both `x != x` and `x == x` (kCgNanTest says why).
// Every arm is evaluated whatever the data. GPU arithmetic does not trap, so a division by zero, a log2 of zero or
// a NaN in an unused arm is not observable; the selects discard it. The GLSL dialect keeps the helpers above byte for
// byte, and the strict Cg keeps them with nv_isnan for each NaN test. Unit tests: tests/rhi/test_gxm_nv2a_branch_free.cpp
// evaluates each of these against the strict form over the whole float domain.
//
// nv_add and nv_mul are written for the USSE rather than as the strict function's tests in order (psp2shaderperf: four
// calls of the earlier select chain cost 121 and 42 cycles, these 24 and 16). A bounded program keeps them wherever a
// bound passes 2^127, which in the game's programs is dozens of calls (89a00942dd99d11e: 41 nv_mul, 21 nv_add).
//   - nv_mul tests each factor in its own select: two cmov.eqzero on the factors, no boolean materialized for `||`.
//     It returns the strict function's bits for every pair, -0 factors included (a -0 compares equal to 0, the rule
//     nv_mulf's select already relies on).
//   - nv_add needs the explicit NaN only for opposite infinities (NV2A facts section 4; an infinity plus a finite value
//     is the IEEE sum). Both operands are infinite exactly when the smaller magnitude exceeds FLT_MAX, and then the
//     product's sign tells opposite infinities from equal ones. A NaN operand gives a NaN through the IEEE sum (and the
//     product's NaN fails `< 0.0`), however min() treats the NaN: the result is a NaN wherever the strict function's
//     is. Its payload is not the strict function's operand (left before right); the native sums of M16-D3a, which a
//     bounded program uses wherever an operand is finite, give the same NaN class and no particular payload, and
//     nothing reads a payload (a NaN colour becomes 1, a NaN position or coordinate is a NaN). Every non-NaN result is
//     bit for bit the strict one's. It needs no NaN test at all.
constexpr const char* kBranchFreeArithmeticHelpers = R"(
uniform vec4 nv_special;
float nv_add(float left, float right) {
    float sum = left + right;
    float smaller = min(abs(left), abs(right));
    float product = left * right;
    float infinite_sum = product < 0.0 ? nv_special.x : sum;
    return smaller > nv_special.w ? infinite_sum : sum;
}
float nv_mul(float left, float right) {
    float product = left * right;
    float left_checked = left == 0.0 ? 0.0 : product;
    return right == 0.0 ? 0.0 : left_checked;
}
float nv_rcp(float value) {
    float reciprocal = 1.0 / value;
    float at_zero = reciprocal < 0.0 ? nv_special.z : nv_special.y;
    return value == 0.0 ? at_zero : reciprocal;
}
float nv_rcc(float value) {
    float reciprocal = nv_rcp(value);
    float sign_probe = reciprocal == 0.0 ? 1.0 / reciprocal : reciprocal;
    float magnitude = min(max(abs(reciprocal), 5.42101086242752217e-20), 18446744073709551616.0);
    float clamped = sign_probe > 0.0 ? magnitude : -magnitude;
    return nv_isnan(reciprocal) ? reciprocal : clamped;
}
float nv_rcc_not_nan(float value) {
    float reciprocal = nv_rcp(value);
    float sign_probe = reciprocal == 0.0 ? 1.0 / reciprocal : reciprocal;
    float magnitude = min(max(abs(reciprocal), 5.42101086242752217e-20), 18446744073709551616.0);
    return sign_probe > 0.0 ? magnitude : -magnitude;
}
float nv_rsq(float value) {
    float root = sqrt(abs(value));
    return nv_rcp(root);
}
)";
constexpr const char* kBranchFreeExpHelper = R"(vec4 nv_exp(float value) {
    float exponential = exp2(value);
    float integer = floor(value);
    float whole = exp2(integer);
    float fraction = value - integer;
    bool saturated = exponential == 0.0 || exponential > 3.4028234663852886e38;
    float x = saturated ? exponential : whole;
    float y = saturated ? 0.0 : fraction;
    return vec4(x, y, exponential, 1.0);
}
)";
constexpr const char* kBranchFreeLogHelper = R"(vec4 nv_log(float value) {
    float magnitude = abs(value);
    float negative_inf = -1.0 / magnitude;
    float logarithm = log2(magnitude);
    float exponent = floor(logarithm);
    float mantissa = magnitude / exp2(exponent);
    bool low = mantissa < 1.0;
    bool high = mantissa >= 2.0;
    float exponent_up = exponent + 1.0;
    float exponent_down = exponent - 1.0;
    float exponent_high = high ? exponent_up : exponent;
    float exponent_fixed = low ? exponent_down : exponent_high;
    float mantissa_halved = mantissa * 0.5;
    float mantissa_doubled = mantissa * 2.0;
    float mantissa_high = high ? mantissa_halved : mantissa;
    float mantissa_fixed = low ? mantissa_doubled : mantissa_high;
    vec4 result = vec4(exponent_fixed, mantissa_fixed, logarithm, 1.0);
    vec4 not_a_number = vec4(magnitude, magnitude, magnitude, 1.0);
    vec4 infinite = vec4(magnitude, 1.0, magnitude, 1.0);
    vec4 zero = vec4(negative_inf, 1.0, negative_inf, 1.0);
    result = nv_isnan(magnitude) ? not_a_number : result;
    result = magnitude > 3.4028234663852886e38 ? infinite : result;
    return magnitude == 0.0 ? zero : result;
}
)";
constexpr const char* kBranchFreeLitHelper = R"(vec4 nv_lit(vec4 value) {
    float diffuse = value.x < 0.0 ? 0.0 : value.x;
    float base = value.y < 0.0 ? 0.0 : value.y;
    float power_low = value.w < -127.99609375 ? -127.99609375 : value.w;
    float power = power_low > 127.99609375 ? 127.99609375 : power_low;
    float general = exp2(nv_mul(power, log2(base)));
    float inverse_base = 1.0 / base;
    float at_zero_base = power > 0.0 ? 0.0 : inverse_base;
    float nonzero_base = base == 0.0 ? at_zero_base : general;
    float lit = power == 0.0 ? 1.0 : nonzero_base;
    float specular = diffuse > 0.0 ? lit : 0.0;
    return vec4(1.0, diffuse, specular, 1.0);
}
)";
constexpr const char* kBranchFreeColourHelpers = R"(float nv_colour(float value) {
    float clamped = min(max(value, 0.0), 1.0);
    return nv_isnan(value) ? 1.0 : clamped;
}
vec4 nv_colour4(vec4 value) {
    return vec4(nv_colour(value.x), nv_colour(value.y), nv_colour(value.z), nv_colour(value.w));
}
)";
constexpr const char* kEntryInitialization = R"(
nv_pos = vec4(0.0, 0.0, 0.0, 1.0);
nv_d0 = nv_pos; nv_d1 = nv_pos;
nv_uv0 = nv_pos; nv_uv1 = nv_pos; nv_uv2 = nv_pos; nv_uv3 = nv_pos;
nv_fog = 0.0;
)";
void append_entry(std::string& code, const VertexGpuSource& result, Dialect dialect, bool branch_free) {
    append_template(code,branch_free ? kBranchFreeColourHelpers : kColourHelpers,dialect);
    std::string signature = "void nv2a_vertex(out vec4 nv_pos, out vec4 nv_d0, out vec4 nv_d1,\n"
            "                 out vec4 nv_uv0, out vec4 nv_uv1, out vec4 nv_uv2, out vec4 nv_uv3, out float nv_fog";
    if (result.auxiliary_outputs) signature += ", out vec4 nv_pts, out vec4 nv_b0, out vec4 nv_b1";
    if (dialect == Dialect::Cg)
        for (auto input : result.inputs) signature += ", vec4 nv_input_"+std::to_string(input);
    signature += ") {";
    append_template(code,signature.c_str(),dialect);
    append_template(code,kEntryInitialization,dialect);
    if (result.auxiliary_outputs) code += "nv_pts = nv_pos; nv_b0 = nv_pos; nv_b1 = nv_pos;\n";
    else append_template(code,"vec4 nv_pts = nv_pos; vec4 nv_b0 = nv_pos; vec4 nv_b1 = nv_pos;\n",dialect);
    code += "int nv_a0 = 0;\n";
}

bool build_gpu_vertex(const Program& program, const VertexGpuLimits& limits, VertexGpuSource& out,
                      std::string& reason, Dialect dialect) {
    out = {};
    reason.clear();
    Bindings bindings;
    std::array<bool, unsigned(IluOp::Lit) + 1> used_ilu{};
    size_t count = 0;
    bool ended = false;
    for (const auto& ins : program.code) {
        if (const auto* name = detail::unimplemented_name(ins.mac)) {
            reason = std::string("unsupported vertex MAC ") + name; return false;
        }
        if (const auto* name = detail::unimplemented_name(ins.ilu)) {
            reason = std::string("unsupported vertex ILU ") + name; return false;
        }
        if (unsigned(ins.mac) > unsigned(MacOp::Arl) || unsigned(ins.ilu) > unsigned(IluOp::Lit) ||
            ins.mac_temp_mask > 15 || ins.ilu_temp_mask > 15 || ins.output_mask > 15 ||
            unsigned(ins.output) > unsigned(Output::None) ||
            (ins.mac_temp > 12 && (ins.mac_temp_mask || (ins.ilu_temp_mask && ins.mac == MacOp::Nop)))) {
            reason = "invalid vertex instruction"; return false;
        }
        if (ins.output != Output::None &&
            (ins.output_mask == 0 || (ins.output_from_ilu ? ins.ilu == IluOp::Nop :
             (ins.mac == MacOp::Nop || ins.mac == MacOp::Arl)))) {
            reason = "invalid vertex output"; return false;
        }
        if (ins.mac != MacOp::Nop && !add_source(ins.a, ins, limits, bindings, reason)) return false;
        if (detail::mac_reads_b(ins.mac) && !add_source(ins.b, ins, limits, bindings, reason)) return false;
        if ((detail::mac_reads_c(ins.mac) || ins.ilu != IluOp::Nop) &&
            !add_source(ins.c, ins, limits, bindings, reason)) return false;
        used_ilu[unsigned(ins.ilu)] = true;
        ++count;
        if (ins.final) { ended = true; break; }
    }
    if (!ended) { reason = "vertex program has no END"; return false; }
    // Spec M27-D2: the native lowering exists only for the Cg dialect with the constant buffer (the GXM renderer's).
    if (limits.arithmetic == VertexArithmetic::Native && (dialect != Dialect::Cg || !limits.cg_constant_buffer)) {
        reason = "native vertex arithmetic is Cg only (spec M27-D2)"; return false;
    }
    VertexGpuSource result;
    result.relative_constants = bindings.relative_constants;
    result.auxiliary_outputs = limits.auxiliary_outputs;
    for (size_t i = 0; i < bindings.inputs.size(); ++i)
        if (bindings.inputs[i]) result.inputs.push_back(uint8_t(i));
    for (size_t i = 0; i < bindings.constants.size(); ++i)
        if (bindings.constants[i]) result.constants.push_back(uint8_t(i));
    if (result.inputs.size() > limits.attributes) { reason = "vertex attribute budget exceeded"; return false; }
    if (result.constants.size() > limits.constants) { reason = "vertex constant budget exceeded"; return false; }
    if (dialect == Dialect::Glsl) {
        result.source = "precision highp float;\nprecision highp int;\n";
        for (const auto input : result.inputs)
            result.source += "attribute vec4 nv_input_" + std::to_string(input) + ";\n";
    }
    if (result.relative_constants) {
        // Facts section 4: relative reads outside c[-96..95] yield zero.
        // Bound the actual load even if a driver speculates both select arms.
        // Cg (M17-D6): the 192 registers are one user buffer, a float4 per guest slot in slot order (index = slot),
        // exactly the bytes UniformPlanner::nv2a_constants copies. 3,072 bytes cannot fit the 128 secondary
        // attributes and a dynamic index is a memory load either way, so the buffer is declared in memory
        // (Shader Compiler User's Guide, "Uniform Buffer Locations"). The GLSL declaration is unchanged.
        // limits.cg_constant_buffer false (the M16 diagnostic bank) keeps the named default uniform.
        const bool padded = padded_constants(limits, true, dialect);
        if (padded)
            // A zero row, the 192 registers, a zero row: UniformPlanner::nv2a_constants writes the two zero rows.
            result.source += "\n#pragma memory_buffer BUFFER[0]\nuniform float4 nv_constants[194] : BUFFER[0];\n";
        else if (dialect == Dialect::Cg && limits.cg_constant_buffer)
            result.source += "\n#pragma memory_buffer BUFFER[0]\nuniform float4 nv_constants[192] : BUFFER[0];\n";
        else result.source += std::string("\nuniform ")+vector_type(dialect)+" nv_constants[192];\n";
        // A padded program reads every register through nv_constant_bounded or a static row; nv_constant_at indexes
        // the unpadded array, so it is left out there.
        if (!padded)
            append_template(result.source,R"(vec4 nv_constant_at(int nv_index) {
    int safe_index = nv_index < 0 ? 0 : (nv_index > 191 ? 191 : nv_index);
    vec4 value = nv_constants[safe_index];
    return nv_index < 0 || nv_index > 191 ? vec4(0.0) : value;
}
)",dialect);
    } else {
        // Cg (M17-D6): static bindings are one register buffer. A user buffer is never dead-stripped and its
        // members are allocated in declaration order, so the layout is a float4 per binding in ascending slot order
        // (result.constants, VertexDrawData::constants()); the PDS preloads it into secondary attributes and the
        // compiler demotes what exceeds the 128-register limit to memory. The pragma precedes the first use of
        // BUFFER[0]. The GLSL keeps its plain uniforms.
        const bool constant_buffer = dialect == Dialect::Cg && limits.cg_constant_buffer;
        if (constant_buffer && !result.constants.empty())
            result.source += "#pragma register_buffer BUFFER[0]\n";
        for (const auto slot : result.constants)
            result.source += std::string("uniform ")+vector_type(dialect)+" nv_constant_" + std::to_string(slot) +
                             (constant_buffer ? " : BUFFER[0];\n" : ";\n");
    }
    // The bounded and native lowerings share the bound tracking (M27-D2); `native` only changes the arithmetic.
    const bool bounded = limits.arithmetic != VertexArithmetic::Strict;
    const bool native = limits.arithmetic == VertexArithmetic::Native;
    // Bounded native Cg is held to M17-D9's "no data-dependent branch" (kBranchFreeArithmeticHelpers). The GLSL
    // dialects and the strict Cg keep their helpers, byte for byte.
    const bool branch_free = bounded && dialect == Dialect::Cg;
    if (dialect == Dialect::Cg) result.source += kCgNanTest;   // before every helper that tests for NaN
    append_template(result.source,branch_free ? kBranchFreeArithmeticHelpers : kArithmeticHelpers,dialect);
    result.arithmetic = limits.arithmetic;
    if (native) result.source += kNativeHelper;
    else if (bounded) append_template(result.source,kBoundedHelper,dialect);
    if (native) result.source += kNativeVectorHelper;
    else if (branch_free) result.source += kBoundedVectorHelper;
    // A native program indexes the buffer directly (NativeIndex), so it has no read helper.
    if (native) {}
    else if (padded_constants(limits, result.relative_constants, dialect)) result.source += kPaddedConstantHelper;
    else if (bounded && result.relative_constants) append_template(result.source,kBoundedConstantHelper,dialect);
    if (used_ilu[unsigned(IluOp::Exp)]) append_template(result.source,branch_free ? kBranchFreeExpHelper : kExpHelper,dialect);
    if (used_ilu[unsigned(IluOp::Log)]) append_template(result.source,branch_free ? kBranchFreeLogHelper : kLogHelper,dialect);
    if (used_ilu[unsigned(IluOp::Lit)]) append_template(result.source,branch_free ? kBranchFreeLitHelper : kLitHelper,dialect);
    append_entry(result.source, result,dialect,branch_free);
    // Bounded programs keep a0.x as an integer-valued float (|a0| <= 1000 is
    // exact), avoiding int arithmetic and conversions per relative read.
    if (bounded) result.source += "float nv_a0f = 0.0;\n";
    // The native lowering's relative rows (NativeIndex): the padded rows of every constant a relative instruction
    // reads, by the same sources emit_instruction reads.
    NativeIndex native_index;
    if (native) {
        for (size_t i = 0; i < count; ++i) {
            const Instruction& ins = program.code[i];
            if (!ins.relative) continue;
            const bool reads = (ins.mac != MacOp::Nop && ins.a.type == RegType::Constant) ||
                               (detail::mac_reads_b(ins.mac) && ins.b.type == RegType::Constant) ||
                               ((detail::mac_reads_c(ins.mac) || ins.ilu != IluOp::Nop) &&
                                ins.c.type == RegType::Constant);
            if (!reads) continue;
            const int row = ins.constant_index + 96 + 1;
            native_index.lowest = native_index.rows ? std::min(native_index.lowest, row) : row;
            native_index.highest = native_index.rows ? std::max(native_index.highest, row) : row;
            native_index.rows = true;
        }
        if (native_index.rows) result.source += "int nv_a0i = " + std::to_string(native_index.initial()) + ";\n";
    }
    for (unsigned i = 0; i < 12; ++i)
        result.source += std::string(vector_type(dialect))+" " + reg_name(i) + " = "+vector_type(dialect)+"(0.0);\n";
    OperationCounts counts;
    BoundTracker tracker;
    for (size_t i = 0; i < count; ++i)
        emit_instruction(result.source, program.code[i], limits, result.relative_constants, dialect, counts,
                         bounded ? &tracker : nullptr, native ? &native_index : nullptr);
    result.bounded_operations = counts.bounded;
    result.strict_operations = counts.strict;
    // r12 is oPos (facts section 4): what the bounds say of the w the program leaves there.
    if (bounded) result.position_w_may_be_nan = tracker.temps[12][3].kind == Bound::Any;
    // Facts 4: colours map NaN to one, then clamp to [0, 1]; back colors too.
    // A bounded colour that cannot be NaN needs only the clamp, whose
    // min/max form equals nv_colour's without the NaN test (and its branch).
    const auto colour = [&](const char* name, Output output) {
        if (bounded && !tracker.colour_may_be_nan(output))
            result.source += std::string(name) + " = clamp(" + name + ", 0.0, 1.0);\n";
        else result.source += std::string(name) + " = nv_colour4(" + name + ");\n";
    };
    colour("nv_d0", Output::D0); colour("nv_d1", Output::D1);
    if (result.auxiliary_outputs) { colour("nv_b0", Output::B0); colour("nv_b1", Output::B1); }
    result.source += "}\n";
    out = std::move(result);
    return true;
}
} // namespace

bool build_glsl_vertex(const Program& program, const VertexGlslLimits& limits, VertexGlsl& out, std::string& reason) {
    return build_gpu_vertex(program,limits,out,reason,Dialect::Glsl);
}
bool build_cg_vertex(const Program& program, const VertexCgLimits& limits, VertexCg& out, std::string& reason) {
    return build_gpu_vertex(program,limits,out,reason,Dialect::Cg);
}
}
