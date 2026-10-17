// M16-D3/D8: shared decoded instruction emission for GLSL ES and native Cg.
// Backend declarations/types differ; NV2A source/destination rules do not.
#include "xshader/glsl_vertex.h"
#include "xshader/cg_vertex.h"
#include "nv2a_ops.h"
#include <array>
#include <cstring>
#include <limits>
#include <utility>

namespace xshader {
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
// Fixed helper templates share arithmetic, not a generated GLSL translation.
// Only the vector type differs. GLSL templates are appended byte-for-byte to
// retain qualified cache identities; native Cg uses its actual float4 type.
void append_template(std::string& code, const char* text, Dialect dialect) {
    if (dialect == Dialect::Glsl) { code += text; return; }
    const std::string helper(text);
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

std::string source_expr(const Source& source, const Instruction& ins, const VertexGpuLimits& limits,
                        bool relative_constants, Dialect dialect) {
    std::string result;
    switch (source.type) {
    case RegType::Temp: result = reg_name(source.index); break;
    case RegType::Input:
        result = (limits.declared_inputs & (1u << ins.input_index)) ?
                 "nv_input_" + std::to_string(ins.input_index) : std::string(vector_type(dialect))+"(0.0)";
        break;
    case RegType::Constant:
        if (ins.relative)
            result = "nv_constant_at(nv_a0 + " + std::to_string(ins.constant_index + 96) + ")";
        else if (relative_constants)
            result = "nv_constants[" + std::to_string(ins.constant_index + 96) + "]";
        else result = "nv_constant_" + std::to_string(ins.constant_index + 96);
        break;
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

void emit_mac(std::string& code, MacOp op, Dialect dialect) {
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

void emit_instruction(std::string& code, const Instruction& ins, const VertexGpuLimits& limits,
                      bool relative_constants, Dialect dialect) {
    const bool mac = ins.mac != MacOp::Nop, ilu = ins.ilu != IluOp::Nop;
    append_template(code,"{\nvec4 nv_mac = vec4(0.0);\nvec4 nv_ilu = vec4(0.0);\n",dialect);
    // Facts §4 dual issue: snapshot all used sources before either destination.
    if (mac) code += std::string(vector_type(dialect))+" nv_a = " + source_expr(ins.a, ins, limits, relative_constants,dialect) + ";\n";
    if (detail::mac_reads_b(ins.mac)) code += std::string(vector_type(dialect))+" nv_b = " + source_expr(ins.b, ins, limits, relative_constants,dialect) + ";\n";
    if (ilu || detail::mac_reads_c(ins.mac)) code += std::string(vector_type(dialect))+" nv_c = " + source_expr(ins.c, ins, limits, relative_constants,dialect) + ";\n";
    if (mac) emit_mac(code, ins.mac,dialect);
    switch (ins.ilu) {
    case IluOp::Mov: code += "nv_ilu = nv_c;\n"; break;
    case IluOp::Rcp: append_template(code,"nv_ilu = vec4(nv_rcp(nv_c.x));\n",dialect); break;
    case IluOp::Rcc: append_template(code,"nv_ilu = vec4(nv_rcc(nv_c.x));\n",dialect); break;
    case IluOp::Rsq: append_template(code,"nv_ilu = vec4(nv_rsq(nv_c.x));\n",dialect); break;
    case IluOp::Exp: code += "nv_ilu = nv_exp(nv_c.x);\n"; break;
    case IluOp::Log: code += "nv_ilu = nv_log(nv_c.x);\n"; break;
    case IluOp::Lit: code += "nv_ilu = nv_lit(nv_c);\n"; break;
    default: break;
    }
    // ILU first; paired MAC-to-r1 is dropped, and r12 aliases oPos.
    if (ilu) write_masked(code, reg_name(mac ? 1 : ins.mac_temp), "nv_ilu", ins.ilu_temp_mask);
    if (mac && ins.mac != MacOp::Arl && !(ilu && ins.mac_temp == 1))
        write_masked(code, reg_name(ins.mac_temp), "nv_mac", ins.mac_temp_mask);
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
constexpr const char* kEntryInitialization = R"(
nv_pos = vec4(0.0, 0.0, 0.0, 1.0);
nv_d0 = nv_pos; nv_d1 = nv_pos;
nv_uv0 = nv_pos; nv_uv1 = nv_pos; nv_uv2 = nv_pos; nv_uv3 = nv_pos;
nv_fog = 0.0;
)";
void append_entry(std::string& code, const VertexGpuSource& result, Dialect dialect) {
    append_template(code,kColourHelpers,dialect);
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
        append_template(result.source,R"(
uniform vec4 nv_constants[192];
vec4 nv_constant_at(int nv_index) {
    int safe_index = nv_index < 0 ? 0 : (nv_index > 191 ? 191 : nv_index);
    vec4 value = nv_constants[safe_index];
    return nv_index < 0 || nv_index > 191 ? vec4(0.0) : value;
}
)",dialect);
    } else {
        for (const auto slot : result.constants)
            result.source += std::string("uniform ")+vector_type(dialect)+" nv_constant_" + std::to_string(slot) + ";\n";
    }
    append_template(result.source,kArithmeticHelpers,dialect);
    if (used_ilu[unsigned(IluOp::Exp)]) append_template(result.source,kExpHelper,dialect);
    if (used_ilu[unsigned(IluOp::Log)]) append_template(result.source,kLogHelper,dialect);
    if (used_ilu[unsigned(IluOp::Lit)]) append_template(result.source,kLitHelper,dialect);
    append_entry(result.source, result,dialect);
    for (unsigned i = 0; i < 12; ++i)
        result.source += std::string(vector_type(dialect))+" " + reg_name(i) + " = "+vector_type(dialect)+"(0.0);\n";
    for (size_t i = 0; i < count; ++i) emit_instruction(result.source, program.code[i], limits, result.relative_constants,dialect);
    result.source += "nv_d0 = nv_colour4(nv_d0);\nnv_d1 = nv_colour4(nv_d1);\n";
    if (result.auxiliary_outputs)
        // Facts 4: back colors have the same NaN-to-one/clamp rule as D0/D1.
        result.source += "nv_b0 = nv_colour4(nv_b0);\nnv_b1 = nv_colour4(nv_b1);\n";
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
