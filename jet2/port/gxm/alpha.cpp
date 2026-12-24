#include "alpha.h"

#include "alpha_rows.h"
#include "prefetch.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <string>

namespace jet2::gxm {
namespace {

std::string_view trimmed(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return s;
}

bool starts(std::string_view s, std::string_view prefix) { return s.substr(0, prefix.size()) == prefix; }

// The next line of `rest`, trimmed.
std::string_view next_line(std::string_view& rest) {
    const size_t end = rest.find('\n');
    const std::string_view line = rest.substr(0, end);
    rest.remove_prefix(end == std::string_view::npos ? rest.size() : end + 1);
    return trimmed(line);
}

// `name = value;` -> value, else empty.
std::string_view assigned(std::string_view line, std::string_view name) {
    if (!starts(line, name) || line.empty() || line.back() != ';') return {};
    std::string_view rest = trimmed(line.substr(name.size(), line.size() - name.size() - 1));
    if (!starts(rest, "=")) return {};
    return trimmed(rest.substr(1));
}

AlphaFormula multiplied(const AlphaFormula& a, const AlphaFormula& b) {
    AlphaFormula out = a;
    out.known = a.known && b.known;
    for (int i = 0; i < 4; ++i) out.texture[i] = static_cast<uint8_t>(a.texture[i] + b.texture[i]);
    out.vertex = static_cast<uint8_t>(a.vertex + b.vertex);
    out.factor = static_cast<uint8_t>(a.factor + b.factor);
    return out;
}

struct Registers {
    AlphaFormula t[4], current, temporary;
};

AlphaFormula one() {
    AlphaFormula f;
    f.known = true;
    return f;
}

// One factor of a stage's alpha; a replicated `(x).aaaa` has x's alpha, a complement proves nothing.
AlphaFormula factor_of(std::string_view word, const Registers& r) {
    for (const std::string_view suffix : {std::string_view(".aaaa"), std::string_view(".a")}) {
        if (word.size() > suffix.size() && word.substr(word.size() - suffix.size()) == suffix && word.front() == '(' &&
            word[word.size() - suffix.size() - 1] == ')')
            word = word.substr(1, word.size() - suffix.size() - 2);
    }
    if (word.size() == 2 && word[0] == 't' && word[1] >= '0' && word[1] <= '3') return r.t[word[1] - '0'];
    if (word == "current") return r.current;
    if (word == "temporary") return r.temporary;
    if (word == "2" || word == "4") return one();   // MODULATE2X, MODULATE4X: only raises it
    AlphaFormula f = one();
    if (word == "v0") f.vertex = 1;
    else if (word == "textureFactor") f.factor = 1;
    else f.known = false;
    return f;
}

AlphaFormula product_of(std::string_view expression, const Registers& r) {
    AlphaFormula out = one();
    while (!expression.empty()) {
        const size_t times = expression.find(" * ");
        out = multiplied(out, factor_of(trimmed(expression.substr(0, times)), r));
        if (times == std::string_view::npos) break;
        expression.remove_prefix(times + 3);
    }
    return out;
}

// ---- register combiner programs --------------------------------------------------------------------------------
// Jet2 writes a combiner program (shaders.cpp) as: the four textures, `float4 r0 = float4(0, 0, 0, 1), r1 = ...;`,
// `r0.a = t0.a;`, then a block a stage, and `float4 result = r0;`. A stage's alpha product is `float aab = X * Y;`,
// computed from the registers as they are before the stage writes any, and a register takes it by
// `REG.a = clamp(aab, -1, 1);`. Every register's alpha is 0 to 1 where its formula is known (texels, the saturated
// diffuse colour and products of them), so the clamp changes nothing.

// The registers whose alpha a stage can read and write.
struct CombinerRegisters {
    AlphaFormula t[4], r0, r1, v0;

    AlphaFormula* named(std::string_view name) {
        if (name.size() == 2 && name[0] == 't' && name[1] >= '0' && name[1] <= '3') return &t[name[1] - '0'];
        if (name == "r0") return &r0;
        if (name == "r1") return &r1;
        if (name == "v0") return &v0;
        return nullptr;
    }
};

// One factor of `aab`: `(REG.a)` is that register's alpha, `(1 - saturate(zero.a))` is 1. Anything else (a constant,
// the specular colour, another channel, a complement) proves nothing.
AlphaFormula combiner_factor(std::string_view word, CombinerRegisters& r) {
    AlphaFormula unknown;
    if (word == "(1 - saturate(zero.a))") return one();
    if (word.size() < 6 || word.front() != '(' || word.substr(word.size() - 3) != ".a)") return unknown;
    const AlphaFormula* reg = r.named(word.substr(1, word.size() - 4));
    return reg != nullptr ? *reg : unknown;
}

// `REG.a = value;`, `REG = value;` and the like: the register `line` writes the alpha of, and what it writes.
bool writes_alpha(std::string_view line, std::string_view& name, std::string_view& value) {
    const size_t equals = line.find(" = ");
    if (equals == std::string_view::npos || line.empty() || line.back() != ';') return false;
    const std::string_view target = line.substr(0, equals);
    const size_t dot = target.find('.');
    name = target.substr(0, dot);
    // a swizzle without `a` (`r0.rgb`) leaves the alpha alone
    if (dot != std::string_view::npos && target.substr(dot).find('a') == std::string_view::npos) return false;
    value = line.substr(equals + 3, line.size() - equals - 4);
    return true;
}

// The formula of a combiner program's `main`, `t` as the texture lines left the four texture registers.
AlphaFormula combiner_formula(std::string_view rest, const AlphaFormula t[4]) {
    AlphaFormula unknown;
    CombinerRegisters r;
    for (int i = 0; i < 4; ++i) r.t[i] = t[i];
    r.v0 = one();
    r.v0.vertex = 1;
    AlphaFormula product;   // the stage's `aab`; unknown until a stage states it
    while (!rest.empty()) {
        const std::string_view line = next_line(rest);
        if (line == "float4 result = r0;") return r.r0;
        if (line == "{") product = unknown;   // a stage begins: the product is its own or none
        if (const std::string_view value = assigned(line, "float aab"); !value.empty()) {
            const size_t times = value.find(" * ");
            product = times == std::string_view::npos
                          ? unknown
                          : multiplied(combiner_factor(trimmed(value.substr(0, times)), r),
                                       combiner_factor(trimmed(value.substr(times + 3)), r));
            continue;
        }
        std::string_view name, value;
        if (!writes_alpha(line, name, value)) continue;
        AlphaFormula* target = r.named(name);
        if (target == nullptr) continue;
        if (line == "r0.a = t0.a;") *target = r.t[0];
        else if (line.substr(name.size(), 5) == ".a = " && value == "clamp(aab, -1, 1)") *target = product;
        else *target = unknown;
    }
    return unknown;
}

}  // namespace

AlphaFormula alpha_formula(std::string_view hlsl) {
    AlphaFormula unknown;
    const size_t test = hlsl.find("if (!(a ");
    if (test == std::string_view::npos) return unknown;
    const std::string_view comparison = hlsl.substr(test + 8, 4);
    const bool equal = starts(comparison, ">= r");
    if (!equal && !starts(comparison, "> r")) return unknown;

    bool opaque[4] = {};   // Fetch() of a texture without alpha returns alpha 1 (Jet2 shaders.cpp PIXEL_OPAQUE)
    for (int i = 0; i < 4; ++i) {
        const std::string opaque_fetch = "return float4(FetchRaw" + std::to_string(i) + "(uv).rgb, 1);";
        opaque[i] = hlsl.find(opaque_fetch) != std::string_view::npos;
    }

    const size_t main = hlsl.find(" main(V2P i)");
    if (main == std::string_view::npos) return unknown;
    std::string_view rest = hlsl.substr(main);
    Registers r;
    bool started = false;
    AlphaFormula stage;
    uint8_t plain = 0;
    while (!rest.empty()) {
        const std::string_view line = next_line(rest);
        for (int i = 0; i < 4; ++i) {
            const char name[] = {'t', static_cast<char>('0' + i), 0};
            if (line == std::string("float4 ") + name + " = float4(1, 1, 1, 1);") r.t[i] = one();
            const std::string_view value = assigned(line, name);
            if (value.empty()) continue;
            r.t[i] = one();
            if (starts(value, "Fetch") || starts(value, "texture")) r.t[i].texture[i] = opaque[i] ? 0 : 1;
            else r.t[i].known = false;
            const std::string n = std::to_string(i), set = "(i.t" + n + ")";
            const std::string scaled = " * textureScale[" + n + "].xy);";
            if (value == "Fetch" + n + "(" + set + ".xy" + scaled.substr(0, scaled.size() - 1) ||
                value == "Fetch" + n + "(" + set + ".xy / " + set + ".w" + scaled.substr(0, scaled.size() - 1))
                plain |= static_cast<uint8_t>(1 << i);
        }
        if (starts(line, "float4 r0 = float4(0, 0, 0, 1), r1 = ")) {
            AlphaFormula result = combiner_formula(rest, r.t);
            result.keeps_equal = equal;
            result.plain = plain;
            return result;
        }
        if (line == "float4 current = v0, temporary = 0;") {
            started = true;
            r.current = one();
            r.current.vertex = 1;
        } else if (const std::string_view value = assigned(line, "float4 alpha"); !value.empty()) {
            stage = product_of(value, r);
        } else if (line == "current = saturate(float4(colour.rgb, alpha.a));") {
            r.current = stage;
        } else if (line == "temporary = saturate(float4(colour.rgb, alpha.a));") {
            r.temporary = stage;
        } else if (line == "float4 result = current;") {
            if (!started) return unknown;
            AlphaFormula result = r.current;
            result.keeps_equal = equal;
            result.plain = plain;
            return result;
        } else if (starts(line, "current") || starts(line, "temporary")) {
            return unknown;
        }
    }
    return unknown;
}

namespace {

// Byte offsets in Jet2's vertex constants (shaders.cpp's cbuffer VSC): the 16 defaults start at 64; a vertex program's
// c[192] follows them; the fixed function's matrices do, and its material diffuse after those.
constexpr uint32_t kDefaults = 64, kProgramConstants = 320, kMaterialDiffuse = 832;
constexpr uint32_t kAlphaOfFloat4 = 12;

VertexAlpha constant_at(uint32_t offset) { return {VertexAlpha::kConstant, 0, static_cast<uint16_t>(offset)}; }

// The source of the w component of register `name` as the program's inputs: `vN` is ATTRn or defaults[n].
VertexAlpha input_alpha(std::string_view hlsl, std::string_view name) {
    if (starts(name, "v")) {
        const std::string declaration = "float4 " + std::string(name) + " = ";
        const size_t at = hlsl.find(declaration);
        if (at == std::string_view::npos) return {};
        const std::string_view value = hlsl.substr(at + declaration.size(), 16);
        const unsigned n = static_cast<unsigned>(std::strtoul(std::string(name.substr(1)).c_str(), nullptr, 10));
        if (starts(value, "i.a")) return {VertexAlpha::kAttribute, static_cast<uint8_t>(n), 0};
        if (starts(value, "defaults[")) return constant_at(kDefaults + 16 * n + kAlphaOfFloat4);
        return {};
    }
    if (starts(name, "c[")) {
        const std::string index(name.substr(2));
        if (index.empty() || !std::isdigit(static_cast<unsigned char>(index[0]))) return {};
        const unsigned n = static_cast<unsigned>(std::strtoul(index.c_str(), nullptr, 10));
        if (n >= 192 || index.find(']') != index.size() - 1) return {};
        return constant_at(kProgramConstants + 16 * n + kAlphaOfFloat4);
    }
    return {};
}

int component(char c) { return c == 'x' ? 0 : c == 'y' ? 1 : c == 'z' ? 2 : c == 'w' ? 3 : -1; }

// The operand `(X.swz)` of `float4 A = (..), B = (..), C = (..);` named by `letter`.
std::string_view operand(std::string_view declaration, char letter) {
    const char head[] = {letter, ' ', '=', ' ', '(', 0};
    const size_t at = declaration.find(head);
    if (at == std::string_view::npos) return {};
    const size_t from = at + 5, close = declaration.find(')', from);
    if (close == std::string_view::npos) return {};
    return declaration.substr(from, close - from);
}

// n of the temporary register `rN` (0 to 15), else -1.
int register_number(std::string_view name) {
    if (name.size() < 2 || name.size() > 3 || name[0] != 'r') return -1;
    int n = 0;
    for (const char c : name.substr(1)) {
        if (c < '0' || c > '9') return -1;
        n = n * 10 + (c - '0');
    }
    return n < 16 ? n : -1;
}

// What lane `lane` (0 to 3) of the operand `X.swzl` holds: an input's or a constant's component, or the w of a
// temporary register that `registers` knows to hold a constant (its bytes into the vertex constants, -1: not known).
VertexAlpha operand_alpha(std::string_view hlsl, std::string_view read, int lane, const int* registers) {
    const size_t dot = read.rfind('.');
    if (dot == std::string_view::npos || read.size() != dot + 5) return {};
    const int from = component(read[dot + 1 + lane]);
    if (from < 0) return {};
    const std::string_view name = read.substr(0, dot);
    if (const int n = register_number(name); n >= 0)
        return from == 3 && registers[n] >= 0 ? constant_at(static_cast<uint32_t>(registers[n])) : VertexAlpha{};
    VertexAlpha alpha = input_alpha(hlsl, name);
    if (alpha.kind == VertexAlpha::kConstant) alpha.offset = static_cast<uint16_t>(alpha.offset - 4 * (3 - from));
    else if (from != 3) alpha = {};   // an attribute's smallest value is kept for w only
    return alpha;
}

// A vertex program (NV2A translation): the last statement that writes oD0.w, `oD0.<mask> = M|L.<swizzle>;`, where the
// block has `float4 M = A;` or `float4 L = C;` and A/C is an input or a constant, or `float4 M = Mul(A, B);` and both
// are constants. A temporary register's w counts as a constant while its last write copied one into it (the character
// programs: `r6.w = c[96].y`, then `oD0 = c[97] * r6`). The program has no branch, so the last write is the value.
VertexAlpha program_alpha(std::string_view hlsl) {
    std::string_view rest = hlsl;
    std::string_view declaration, m, l;
    VertexAlpha found{VertexAlpha::kOne};
    // The constant each temporary register's w holds, as bytes into the vertex constants; -1: none known. An
    // instruction reads its operands before it writes, so they are looked up as the registers were when it began.
    int registers[16], at_declaration[16];
    std::fill(std::begin(registers), std::end(registers), -1);
    std::copy(std::begin(registers), std::end(registers), std::begin(at_declaration));
    while (!rest.empty()) {
        const std::string_view line = next_line(rest);
        if (starts(line, "float4 A = ")) {
            declaration = line, m = l = {};
            std::copy(std::begin(registers), std::end(registers), std::begin(at_declaration));
        }
        if (starts(line, "float4 M = ")) m = assigned(line, "float4 M");
        if (starts(line, "float4 L = ")) l = assigned(line, "float4 L");
        const size_t dot = line.find('.'), equals = line.find(" = ");
        if (dot == std::string_view::npos || equals == std::string_view::npos || dot > equals) continue;
        const int written = register_number(line.substr(0, dot));
        const bool colour = line.substr(0, dot) == "oD0";
        if (written < 0 && !colour) continue;
        const std::string_view mask = line.substr(dot + 1, equals - dot - 1);
        const size_t position = mask.find('w');
        if (position == std::string_view::npos) continue;
        // what the w written is: unknown, unless the statement is one of the shapes above
        VertexAlpha alpha;
        const std::string_view source = line.substr(equals + 3);   // `L.xyzw;`
        const std::string_view value = source.empty() ? std::string_view() : source[0] == 'M' ? m
                                       : source[0] == 'L' ? l : std::string_view();
        if (source.size() >= 4 && source[1] == '.' && source.back() == ';' && position < source.size() - 3) {
            const int lane = component(source[2 + position]);
            if (lane >= 0 && (value == "A" || value == "C")) {
                alpha = operand_alpha(hlsl, operand(declaration, value[0]), lane, at_declaration);
            } else if (lane >= 0 && value == "Mul(A, B)") {
                const VertexAlpha a = operand_alpha(hlsl, operand(declaration, 'A'), lane, at_declaration);
                const VertexAlpha b = operand_alpha(hlsl, operand(declaration, 'B'), lane, at_declaration);
                if (a.kind == VertexAlpha::kConstant && b.kind == VertexAlpha::kConstant)
                    alpha = {VertexAlpha::kProduct, 0, a.offset, b.offset};
            }
        }
        if (colour) found = alpha;
        else registers[written] = alpha.kind == VertexAlpha::kConstant ? alpha.offset : -1;
    }
    return found;
}

// The float at `offset` bytes of the constants; false when the bytes end before it or it is no finite number.
bool finite_constant(const void* constants, uint32_t bytes, uint32_t offset, float& value) {
    if (constants == nullptr || offset + sizeof value > bytes) return false;
    std::memcpy(&value, static_cast<const uint8_t*>(constants) + offset, sizeof value);
    return std::isfinite(value);
}

}  // namespace

VertexAlpha vertex_alpha(std::string_view hlsl) {
    if (hlsl.find("o.d0 = saturate(float4(diffuse, md.a));") != std::string_view::npos) {
        if (hlsl.find("float4 md = materialDiffuse;") != std::string_view::npos)
            return constant_at(kMaterialDiffuse + kAlphaOfFloat4);
        if (hlsl.find("float4 md = v3;") != std::string_view::npos) return input_alpha(hlsl, "v3");
        return {};
    }
    if (hlsl.find("o.d0 = v3;") != std::string_view::npos) return input_alpha(hlsl, "v3");
    if (hlsl.find("o.d0 = saturate(oD0);") != std::string_view::npos) return program_alpha(hlsl);
    return {};
}

float constant_vertex_alpha(const VertexAlpha& from, const void* constants, uint32_t bytes) {
    float value = 0, factor = 1;
    switch (from.kind) {
        case VertexAlpha::kOne:
            return 1;
        case VertexAlpha::kProduct:
            if (!finite_constant(constants, bytes, from.factor, factor)) return -1;
            [[fallthrough]];
        case VertexAlpha::kConstant:
            if (!finite_constant(constants, bytes, from.offset, value)) return -1;
            break;
        default:
            return -1;
    }
    // the program's Mul gives 0 for 0 times anything, which the product of two finite numbers is anyway
    const float alpha = value * factor;
    return alpha > 1 ? 1 : alpha;
}

AlphaInput alpha_input(float value) {
    if (!(value >= 0) || !std::isfinite(value)) return AlphaInput::kUnknown;
    return value == 0 ? AlphaInput::kZero : AlphaInput::kFinite;   // -0.0 == 0
}

AlphaInput vertex_input(float smallest, float largest) {
    if (!(smallest >= 0) || !std::isfinite(largest)) return AlphaInput::kUnknown;
    return smallest == 0 && largest == 0 ? AlphaInput::kZero : AlphaInput::kFinite;
}

AlphaInput constant_vertex_input(const VertexAlpha& from, const void* constants, uint32_t bytes) {
    float value = 0, factor = 1;
    switch (from.kind) {
        case VertexAlpha::kOne:
            return AlphaInput::kFinite;
        case VertexAlpha::kProduct:
            if (!finite_constant(constants, bytes, from.factor, factor)) return AlphaInput::kUnknown;
            [[fallthrough]];
        case VertexAlpha::kConstant:
            if (!finite_constant(constants, bytes, from.offset, value)) return AlphaInput::kUnknown;
            break;
        default:
            return AlphaInput::kUnknown;
    }
    // The program's Mul gives 0 for 0 times anything, and both numbers are finite here. A product of two other numbers
    // that only rounds to 0 on this side is not taken as 0.
    if (value == 0 || factor == 0) return AlphaInput::kZero;
    return value > 0 && factor > 0 ? AlphaInput::kFinite : AlphaInput::kUnknown;
}

bool every_fragment_fails(const AlphaFormula& formula, const AlphaInputs& inputs, float reference) {
    // a >= r keeps an alpha of 0 when r is 0 (alpha.h); a NaN reference fails the comparison
    if (!formula.known || !(reference >= (formula.keeps_equal ? 1.0f : 0.0f))) return false;
    bool zero = false;
    // false for a multiplied input that may be anything
    const auto take = [&](AlphaInput input, unsigned times) {
        if (times == 0) return true;
        zero = zero || input == AlphaInput::kZero;
        return input != AlphaInput::kUnknown;
    };
    for (int unit = 0; unit < 4; ++unit)
        if (!take(inputs.texture[unit], formula.texture[unit])) return false;
    return take(inputs.vertex, formula.vertex) && take(inputs.factor, formula.factor) && zero;
}

uint8_t min_alpha_bgra8(const uint8_t* data, uint32_t width, uint32_t height, uint32_t row_pitch) {
    uint8_t smallest = 255;
    for (uint32_t y = 0; y < height && smallest != 0; ++y)
        smallest = std::min(smallest, rows::smallest_alpha_bgra8(data + static_cast<size_t>(y) * row_pitch, width));
    return smallest;
}

namespace {

// Calls `block(bytes)` for every 4x4 block of a level until it has found 0.
template <typename Block>
uint8_t smallest_of_blocks(const uint8_t* blocks, uint32_t width, uint32_t height, uint32_t row_pitch,
                           uint32_t block_bytes, Block block) {
    uint8_t smallest = 255;
    for (uint32_t y = 0; y < (height + 3) / 4 && smallest != 0; ++y) {
        const uint8_t* row = blocks + static_cast<size_t>(y) * row_pitch;
        for (uint32_t x = 0; x < (width + 3) / 4 && smallest != 0; ++x) {
            const uint8_t* const at = row + static_cast<size_t>(x) * block_bytes;
            jet2gxm::prefetch_ahead(at);
            const uint8_t alpha = block(at);
            if (alpha < smallest) smallest = alpha;
        }
    }
    return smallest;
}

// The number of set bits, for words with few: the Cortex-A9 has no instruction for it.
uint32_t set_bits(uint32_t word) {
    uint32_t count = 0;
    for (; word != 0; word &= word - 1) ++count;
    return count;
}

// Bit 2i for each texel i of a BC1 block that is transparent: index 3 of a block of three colours.
uint32_t transparent_bc1(const uint8_t* b) {
    if ((b[0] | b[1] << 8) > (b[2] | b[3] << 8)) return 0;
    uint32_t indices;
    std::memcpy(&indices, b + 4, 4);
    return indices & indices >> 1 & 0x55555555u;
}

// Bit 4i for each nibble i of a word that is 0.
uint32_t zero_nibbles(uint32_t word) {
    word |= word >> 1;
    word |= word >> 2;
    return ~word & 0x11111111u;
}

// The indices that four 3-bit indices of a 12 bit value are, bit n for index n.
struct IndexTable {
    uint8_t used[4096];
    constexpr IndexTable() : used() {
        for (uint32_t v = 0; v < 4096; ++v)
            used[v] = static_cast<uint8_t>(1 << (v & 7) | 1 << (v >> 3 & 7) | 1 << (v >> 6 & 7) | 1 << (v >> 9));
    }
};
constexpr IndexTable kIndices;

// The indices that the 16 texels of a BC3 block use.
uint32_t used_indices_bc3(const uint8_t* b) {
    uint32_t low, high = b[6] | b[7] << 8;
    std::memcpy(&low, b + 2, 4);
    return kIndices.used[low & 0xFFF] | kIndices.used[low >> 12 & 0xFFF] | kIndices.used[(low >> 24 | high << 8) & 0xFFF] |
           kIndices.used[high >> 4];
}

// The texels of alpha 0 of the first `in_x` columns and `in_y` rows of a block.
uint32_t zeros_of_bc1(const uint8_t* b, uint32_t in_x, uint32_t in_y) {
    const uint32_t columns = 0x01010101u * (0x55u >> (8 - 2 * in_x));
    const uint32_t lines = in_y >= 4 ? ~0u : (1u << (8 * in_y)) - 1;
    return set_bits(transparent_bc1(b) & columns & lines);
}

uint32_t zeros_of_bc2(const uint8_t* b, uint32_t in_x, uint32_t in_y) {
    uint32_t words[2];
    std::memcpy(words, b, sizeof words);
    const uint32_t columns = 0x00010001u * (0x1111u >> (16 - 4 * in_x));   // two rows of four nibbles a word
    uint32_t zero = 0;
    for (uint32_t half = 0; half < 2 && in_y > 2 * half; ++half) {
        const uint32_t lines = in_y - 2 * half >= 2 ? ~0u : 0xFFFFu;
        zero += set_bits(zero_nibbles(words[half]) & columns & lines);
    }
    return zero;
}

uint32_t zeros_of_bc3(const uint8_t* b, uint32_t in_x, uint32_t in_y) {
    const uint32_t a0 = b[0], a1 = b[1];
    // the indices the census counts as 0: an endpoint of 0, and in six value mode index 6 and, with both endpoints 0,
    // the values between them (not the eight value mode's values that only truncate to 0)
    uint32_t zero_index = (a0 == 0 ? 1u : 0) | (a1 == 0 ? 2u : 0);
    if (a0 <= a1) zero_index |= 1u << 6 | (a0 == 0 && a1 == 0 ? 0x3Cu : 0);
    if ((used_indices_bc3(b) & zero_index) == 0) return 0;
    uint32_t zero = 0;
    for (uint32_t y = 0; y < in_y; ++y) {
        // four 3-bit indices a row of texels: 12 bits, and the four rows are 48
        const uint8_t* at = b + 2 + (y / 2) * 3;
        const uint32_t pair = at[0] | at[1] << 8 | static_cast<uint32_t>(at[2]) << 16;
        const uint32_t line = pair >> (12 * (y % 2));
        for (uint32_t x = 0; x < in_x; ++x) zero += zero_index >> (line >> (3 * x) & 7) & 1;
    }
    return zero;
}

}  // namespace

// Three-colour mode (colour0 <= colour1) has index 3 = transparent black.
uint8_t min_alpha_bc1(const uint8_t* blocks, uint32_t width, uint32_t height, uint32_t row_pitch) {
    for (uint32_t y = 0; y < (height + 3) / 4; ++y)
        if (rows::transparent_in_bc1(blocks + static_cast<size_t>(y) * row_pitch, (width + 3) / 4)) return 0;
    return 255;
}

// Four bits of alpha a texel: a nibble of 0 is found in a word at once, and a word of nibbles of 15 left.
uint8_t min_alpha_bc2(const uint8_t* blocks, uint32_t width, uint32_t height, uint32_t row_pitch) {
    return smallest_of_blocks(blocks, width, height, row_pitch, 16, [](const uint8_t* b) -> uint8_t {
        uint32_t words[2];
        std::memcpy(words, b, sizeof words);
        if ((words[0] & words[1]) == 0xFFFFFFFFu) return 255;
        if ((zero_nibbles(words[0]) | zero_nibbles(words[1])) != 0) return 0;
        uint8_t smallest = 15;
        for (int i = 0; i < 8; ++i) {
            if ((b[i] & 15) < smallest) smallest = b[i] & 15;
            if ((b[i] >> 4) < smallest) smallest = static_cast<uint8_t>(b[i] >> 4);
        }
        return static_cast<uint8_t>(smallest * 17);
    });
}

// Two endpoints and a 3-bit index a texel: eight values when a0 > a1, else six with 0 and 255. The values fall in
// order, so the smallest of those used is that of the first used one in the order, and only it is worked out.
uint8_t min_alpha_bc3(const uint8_t* blocks, uint32_t width, uint32_t height, uint32_t row_pitch) {
    return smallest_of_blocks(blocks, width, height, row_pitch, 16, [](const uint8_t* b) -> uint8_t {
        const uint32_t a0 = b[0], a1 = b[1], used = used_indices_bc3(b);
        if (a0 > a1) {
            // in order: 1 (a1), 7, 6, ... 2, 0 (a0)
            if (used & 2) return static_cast<uint8_t>(a1);
            const uint32_t between = used & 0xFC;
            if (between == 0) return static_cast<uint8_t>(a0);
            const uint32_t n = 31 - static_cast<uint32_t>(__builtin_clz(between));
            return static_cast<uint8_t>(((8 - n) * a0 + (n - 1) * a1) / 7);
        }
        // in order: 6 (0), 0 (a0), 2, ... 5, 1 (a1), 7 (255)
        if (used & 1 << 6) return 0;
        if (used & 1) return static_cast<uint8_t>(a0);
        const uint32_t between = used & 0x3C;
        if (between != 0) {
            const uint32_t n = static_cast<uint32_t>(__builtin_ctz(between));
            return static_cast<uint8_t>(((6 - n) * a0 + (n - 1) * a1) / 5);
        }
        return static_cast<uint8_t>(used & 2 ? a1 : 255);
    });
}

uint8_t block_texel_alpha(gpu::Format format, const uint8_t* b, uint32_t i) {
    if (format == gpu::FORMAT_BC1) {
        // three colours (colour0 <= colour1): index 3 is transparent black
        if ((b[0] | b[1] << 8) > (b[2] | b[3] << 8)) return 255;
        return (b[4 + i / 4] >> (2 * (i % 4)) & 3) == 3 ? 0 : 255;
    }
    if (format == gpu::FORMAT_BC2) return static_cast<uint8_t>((b[i / 2] >> (4 * (i % 2)) & 15) * 17);
    // BC3, as min_alpha_bc3 reads it
    const int a0 = b[0], a1 = b[1];
    uint64_t indices = 0;
    std::memcpy(&indices, b + 2, 6);
    const int n = static_cast<int>(indices >> (3 * i)) & 7;
    if (n == 0) return static_cast<uint8_t>(a0);
    if (n == 1) return static_cast<uint8_t>(a1);
    if (a0 > a1) return static_cast<uint8_t>(((8 - n) * a0 + (n - 1) * a1) / 7);
    return n == 6 ? 0 : n == 7 ? 255 : static_cast<uint8_t>(((6 - n) * a0 + (n - 1) * a1) / 5);
}

ZeroAlpha zero_alpha(const gpu::State& s, bool has_depth) {
    if (has_depth && ((s.depthEnable && s.depthWrite) || (s.stencilEnable && s.stencilWrite != 0)))
        return ZeroAlpha::kWritesDepthOrStencil;
    const bool colour_kept = s.srcColour == gpu::BLEND_SRC_ALPHA &&
                             (s.dstColour == gpu::BLEND_INV_SRC_ALPHA || s.dstColour == gpu::BLEND_ONE);
    const bool alpha_kept = s.dstAlpha == gpu::BLEND_ONE || s.dstAlpha == gpu::BLEND_INV_SRC_ALPHA ||
                            s.dstAlpha == gpu::BLEND_INV_SRC_COLOR;
    const bool adds = s.blendOp == gpu::OP_ADD || s.blendOp == gpu::OP_REV_SUBTRACT;
    return s.blendEnable && adds && colour_kept && alpha_kept ? ZeroAlpha::kChangesNothing : ZeroAlpha::kBlendFactors;
}

bool blend_copies_at_alpha_one(const gpu::State& s) {
    const bool src = (s.srcColour == gpu::BLEND_SRC_ALPHA || s.srcColour == gpu::BLEND_ONE) &&
                     (s.srcAlpha == gpu::BLEND_SRC_ALPHA || s.srcAlpha == gpu::BLEND_ONE);
    const bool dst_colour = s.dstColour == gpu::BLEND_INV_SRC_ALPHA || s.dstColour == gpu::BLEND_ZERO;
    // an alpha channel that adds the destination's saturates to 1, which is what the source has
    const bool dst_alpha = s.dstAlpha == gpu::BLEND_INV_SRC_ALPHA || s.dstAlpha == gpu::BLEND_ZERO ||
                           s.dstAlpha == gpu::BLEND_ONE;
    return s.blendEnable && s.blendOp == gpu::OP_ADD && src && dst_colour && dst_alpha;
}

uint32_t zero_alpha_texels(gpu::Format format, const uint8_t* data, uint32_t width, uint32_t height,
                           uint32_t row_pitch) {
    uint32_t zero = 0;
    if (format == gpu::FORMAT_BGRA8) {
        for (uint32_t y = 0; y < height; ++y)
            zero += rows::zero_alphas_bgra8(data + static_cast<size_t>(y) * row_pitch, width);
        return zero;
    }
    const uint32_t block_bytes = format == gpu::FORMAT_BC1 ? 8 : 16;
    for (uint32_t y = 0; y < height; y += 4) {
        const uint8_t* row = data + static_cast<size_t>(y / 4) * row_pitch;
        for (uint32_t x = 0; x < width; x += 4) {
            const uint8_t* b = row + static_cast<size_t>(x / 4) * block_bytes;
            const uint32_t in_x = std::min(width - x, 4u), in_y = std::min(height - y, 4u);
            zero += format == gpu::FORMAT_BC1   ? zeros_of_bc1(b, in_x, in_y)
                    : format == gpu::FORMAT_BC2 ? zeros_of_bc2(b, in_x, in_y)
                                                : zeros_of_bc3(b, in_x, in_y);
        }
    }
    return zero;
}

AlphaDecision prove_alpha_test(const AlphaFormula& formula, const AlphaBounds& bounds, uint32_t reference) {
    if (!formula.known) return AlphaDecision::kKeptFormula;
    float lowest = 1;
    const auto take = [&](float smallest, unsigned times) {
        for (unsigned i = 0; i < times; ++i) lowest *= smallest > 1 ? 1 : smallest;
        return times == 0 || (smallest >= 0 && lowest * 255 >= static_cast<float>(reference + 1) - 0.001f);
    };
    for (int i = 0; i < 4; ++i)
        if (!take(bounds.texture[i], formula.texture[i])) return AlphaDecision::kKeptTexture;
    if (!take(bounds.vertex, formula.vertex)) return AlphaDecision::kKeptVertex;
    if (!take(bounds.factor, formula.factor)) return AlphaDecision::kKeptFactor;
    if (lowest * 255 < static_cast<float>(reference + 1) - 0.001f) return AlphaDecision::kKeptTexture;
    return AlphaDecision::kRemovedOpaque;
}

bool alpha_is_one(const AlphaFormula& formula, const AlphaBounds& bounds) {
    for (int i = 0; i < 4; ++i)
        if (formula.texture[i] != 0 && !(bounds.texture[i] >= 1)) return false;
    return formula.known && (formula.vertex == 0 || bounds.vertex >= 1) && (formula.factor == 0 || bounds.factor >= 1);
}

}  // namespace jet2::gxm
