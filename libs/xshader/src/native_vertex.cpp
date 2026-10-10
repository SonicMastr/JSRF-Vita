// M16-D6: compile instruction selectors once, leaving ordinary C++ float32
// expressions for the host compiler. NV2A semantics are M3b facts sections 3/4.
#include "xshader/native_vertex.h"
#include "nv2a_ops.h"
#include <array>
#include <cstring>
#include <limits>

namespace xshader {
NativeVertexKernel match_native_vertex(const NativeVertexEntry* entries, size_t entry_count,
                                      const uint32_t* words, size_t word_count) {
    if (!words || !entries || word_count == 0 ||
        word_count > std::numeric_limits<size_t>::max() / sizeof(uint32_t)) return nullptr;
    for (size_t i = 0; i < entry_count; ++i) {
        const auto& entry = entries[i];
        if (entry.words && entry.kernel && entry.word_count == word_count &&
            std::memcmp(entry.words, words, word_count * sizeof(uint32_t)) == 0) return entry.kernel;
    }
    return nullptr;
}

namespace {
using Value = std::array<std::string, 4>;
constexpr Value::size_type kComponents = 4;

bool identifier(const std::string& name) {
    const auto letter = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); };
    if (name.empty() || !letter(name[0])) return false;
    for (const char c : name)
        if (!letter(c) && !(c >= '0' && c <= '9') && c != '_') return false;
    return name.compare(0, 3, "nv_") == 0; // generated names are prefixed, avoiding C++ keywords
}

bool valid_source(const Source& s, const Instruction& ins) {
    for (const auto component : s.swizzle) if (component > 3) return false;
    switch (s.type) {
    case RegType::Temp: return s.index < 13;
    case RegType::Input: return ins.input_index < 16;
    case RegType::Constant: return ins.constant_index >= -96 && ins.constant_index <= 95;
    }
    return false;
}

bool validate(const Instruction& ins, std::string& reason) {
    if (unsigned(ins.mac) > unsigned(MacOp::Arl) || unsigned(ins.ilu) > unsigned(IluOp::Lit)) {
        reason = "invalid vertex opcode"; return false;
    }
    if (const char* name = detail::unimplemented_name(ins.mac)) { reason = name; return false; }
    if (const char* name = detail::unimplemented_name(ins.ilu)) { reason = name; return false; }
    const bool mac = ins.mac != MacOp::Nop, ilu = ins.ilu != IluOp::Nop;
    if ((mac && !valid_source(ins.a, ins)) ||
        (detail::mac_reads_b(ins.mac) && !valid_source(ins.b, ins)) ||
        ((ilu || detail::mac_reads_c(ins.mac)) && !valid_source(ins.c, ins))) {
        reason = "invalid vertex source"; return false;
    }
    if (ins.mac_temp_mask > 15 || ins.ilu_temp_mask > 15 || ins.output_mask > 15 ||
        unsigned(ins.output) > unsigned(Output::None) ||
        (((mac && ins.mac != MacOp::Arl && ins.mac_temp_mask) || (!mac && ilu && ins.ilu_temp_mask)) &&
         ins.mac_temp >= 13)) {
        reason = "invalid vertex destination"; return false;
    }
    if (ins.output != Output::None && (!ins.output_mask ||
        (ins.output_from_ilu ? !ilu : (!mac || ins.mac == MacOp::Arl)))) {
        reason = "invalid vertex output unit"; return false;
    }
    return true;
}

// Names, rather than mutable register arrays, form the compile-time register
// file. This exposes dead writes and source reuse to the native compiler.
struct Emitter {
    std::string code;
    std::array<Value, 13> temps;
    std::array<Value, 11> outputs;
    std::string address = "0";

    Emitter() {
        for (auto& t : temps) t.fill("0.0f");
        temps[12][3] = "1.0f"; // r12 aliases oPos (M3b facts section 4)
        for (auto& o : outputs) o = {{"0.0f", "0.0f", "0.0f", "1.0f"}};
    }

    std::string source(const Source& s, const Instruction& ins, size_t lane) const {
        const auto component = s.swizzle[lane];
        std::string value;
        switch (s.type) {
        case RegType::Temp: value = temps[s.index][component]; break;
        case RegType::Input:
            value = "in.v[" + std::to_string(ins.input_index) + "][" + std::to_string(component) + "]";
            break;
        case RegType::Constant:
            if (ins.relative) {
                value = "detail::native_constant(constants, " + address + " + " +
                        std::to_string(ins.constant_index + 96) + ", " + std::to_string(component) + ")";
            } else {
                value = "constants[" + std::to_string(ins.constant_index + 96) + "][" +
                        std::to_string(component) + "]";
            }
            break;
        }
        return s.negate ? "-(" + value + ")" : value;
    }

    std::string local(const std::string& name, const std::string& expression) {
        code += "        [[maybe_unused]] const float " + name + " = " + expression + ";\n";
        return name;
    }

    Value mac(const Instruction& ins, const std::string& id) {
        Value result{{"0.0f", "0.0f", "0.0f", "0.0f"}};
        if (ins.mac == MacOp::Nop || ins.mac == MacOp::Arl) return result;
        if (ins.mac == MacOp::Dp3 || ins.mac == MacOp::Dp4 || ins.mac == MacOp::Dph) {
            const int count = ins.mac == MacOp::Dp4 ? 4 : 3;
            const std::string dot = id + "dot";
            code += "        [[maybe_unused]] float " + dot + " = detail::mul0(" + source(ins.a, ins, 0) + ", " +
                    source(ins.b, ins, 0) + ");\n";
            for (int lane = 1; lane < count; ++lane)
                code += "        " + dot + " = " + dot + " + detail::mul0(" + source(ins.a, ins, size_t(lane)) +
                        ", " + source(ins.b, ins, size_t(lane)) + ");\n";
            if (ins.mac == MacOp::Dph)
                code += "        " + dot + " = " + dot + " + " + source(ins.b, ins, 3) + ";\n";
            // Each partial sum is a float32 assignment; never a fused dot.
            result.fill(dot);
            return result;
        }
        if (ins.mac == MacOp::Dst) {
            result[0] = "1.0f";
            result[1] = local(id + "m1", "detail::mul0(" + source(ins.a, ins, 1) + ", " + source(ins.b, ins, 1) + ")");
            result[2] = local(id + "m2", source(ins.a, ins, 2));
            result[3] = local(id + "m3", source(ins.b, ins, 3));
            return result;
        }
        for (size_t lane = 0; lane < kComponents; ++lane) {
            const std::string a = source(ins.a, ins, lane);
            const std::string b = detail::mac_reads_b(ins.mac) ? source(ins.b, ins, lane) : "";
            const std::string c = detail::mac_reads_c(ins.mac) ? source(ins.c, ins, lane) : "";
            std::string expr;
            switch (ins.mac) {
            case MacOp::Mov: expr = a; break;
            case MacOp::Mul: expr = "detail::mul0(" + a + ", " + b + ")"; break;
            case MacOp::Add: expr = a + " + " + c; break;
            case MacOp::Mad: expr = "detail::mul0(" + a + ", " + b + ") + " + c; break;
            case MacOp::Min: expr = "detail::minimum(" + a + ", " + b + ")"; break;
            case MacOp::Max: expr = "detail::maximum(" + a + ", " + b + ")"; break;
            case MacOp::Slt: expr = a + " < " + b + " ? 1.0f : 0.0f"; break;
            case MacOp::Sge: expr = a + " >= " + b + " ? 1.0f : 0.0f"; break;
            default: break; // validation rejected unsupported operations
            }
            result[lane] = local(id + "m" + std::to_string(lane), expr);
        }
        return result;
    }

    Value ilu(const Instruction& ins, const std::string& id) {
        Value result{{"0.0f", "0.0f", "0.0f", "0.0f"}};
        if (ins.ilu == IluOp::Nop) return result;
        if (ins.ilu == IluOp::Mov) {
            for (size_t lane = 0; lane < kComponents; ++lane)
                result[lane] = local(id + "i" + std::to_string(lane), source(ins.c, ins, lane));
        } else if (ins.ilu == IluOp::Exp || ins.ilu == IluOp::Log || ins.ilu == IluOp::Lit) {
            const auto name = id + "coefficients";
            const auto c = source(ins.c, ins, 0);
            const auto expression = ins.ilu == IluOp::Exp ? "detail::exponential_coefficients(" + c + ")" :
                ins.ilu == IluOp::Log ? "detail::logarithm_coefficients(" + c + ")" :
                "detail::light_coefficients(" + c + ", " + source(ins.c, ins, 1) + ", " + source(ins.c, ins, 3) + ")";
            code += "        [[maybe_unused]] const auto " + name + " = " + expression + ";\n";
            for (size_t lane = 0; lane < kComponents; ++lane)
                result[lane] = name + "[" + std::to_string(lane) + "]";
        } else {
            const auto c = source(ins.c, ins, 0);
            const auto expr = ins.ilu == IluOp::Rcp ? "1.0f / (" + c + ")" :
                              ins.ilu == IluOp::Rsq ? "detail::reciprocal_square_root(" + c + ")" :
                              "detail::clamp_away_zero_inf(1.0f / (" + c + "))";
            result.fill(local(id + "i", expr));
        }
        return result;
    }

    static void write(Value& destination, const Value& value, uint8_t mask) {
        for (size_t lane = 0; lane < kComponents; ++lane)
            if (mask & (8 >> lane)) destination[lane] = value[lane];
    }

    void instruction(const Instruction& ins, size_t index) {
        const auto id = "nv_s" + std::to_string(index) + "_";
        // Both results and ARL's operand read the old register names. Only
        // afterward are the compile-time bindings committed (dual issue).
        const auto m = mac(ins, id), i = ilu(ins, id);
        if (ins.mac == MacOp::Arl) {
            code += "        [[maybe_unused]] const int " + id + "a0 = detail::address_register(" +
                    source(ins.a, ins, 0) + ");\n";
            address = id + "a0";
        }
        const bool has_mac = ins.mac != MacOp::Nop, has_ilu = ins.ilu != IluOp::Nop;
        if (has_ilu && ins.ilu_temp_mask) write(temps[has_mac ? 1 : ins.mac_temp], i, ins.ilu_temp_mask);
        if (has_mac && ins.mac != MacOp::Arl && ins.mac_temp_mask && !(has_ilu && ins.mac_temp == 1))
            write(temps[ins.mac_temp], m, ins.mac_temp_mask);
        if (ins.output != Output::None) {
            const auto& value = ins.output_from_ilu ? i : m;
            if (ins.output == Output::Fog) outputs[size_t(Output::Fog)][0] = value[0];
            else write(ins.output == Output::Pos ? temps[12] : outputs[size_t(ins.output)], value, ins.output_mask);
        }
    }

    void finish() {
        for (size_t lane = 0; lane < kComponents; ++lane) {
            const auto k = std::to_string(lane);
            code += "        out.pos[" + k + "] = " + temps[12][lane] + ";\n";
            code += "        out.d0[" + k + "] = detail::colour_channel(" + outputs[size_t(Output::D0)][lane] + ");\n";
            code += "        out.d1[" + k + "] = detail::colour_channel(" + outputs[size_t(Output::D1)][lane] + ");\n";
            for (size_t t = 0; t < 4; ++t)
                code += "        out.t[" + std::to_string(t) + "][" + k + "] = " + outputs[size_t(Output::T0) + t][lane] + ";\n";
        }
        code += "        out.fog = " + outputs[size_t(Output::Fog)][0] + ";\n";
    }
};
} // namespace

bool build_native_vertex(const Program& program, const std::string& function_name,
                         std::string& source, std::string& reason) {
    source.clear(); reason.clear();
    if (!identifier(function_name)) { reason = "native function name must start nv_ and be an identifier"; return false; }
    if (program.code.empty()) { reason = "empty vertex program"; return false; }
    Emitter emitter;
    for (size_t index = 0; index < program.code.size(); ++index) {
        const auto& ins = program.code[index];
        if (!validate(ins, reason)) return false;
        emitter.instruction(ins, index);
        if (ins.final) break;
    }
    emitter.finish();
    source = "void " + function_name + "(const float (&constants)[192][4], const VertexIn* inputs, size_t count, VertexOut* outputs) {\n"
             "    (void)constants;\n"
             "    for (size_t vertex = 0; vertex < count; ++vertex) {\n"
             "        [[maybe_unused]] const auto& in = inputs[vertex];\n"
             "        auto& out = outputs[vertex];\n" + emitter.code + "    }\n}\n";
    return true;
}
} // namespace xshader
