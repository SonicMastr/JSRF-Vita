#include <doctest/doctest.h>
#include "gxm/m17/nv2a_vertex_cg.h"
#include "../xshader/microcode_builder.h"
#include "../xshader/native_fixtures.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <limits>
#include <memory>
#include <random>
#include <string>
#include <vector>

// M17-D9 "Parallel mode": a bounded NV2A vertex program has no data-dependent branch, so the helpers and the window
// tail of the bounded Cg are written with selects (glsl_vertex.cpp kBranchFreeArithmeticHelpers, nv2a_vertex_cg.cpp
// kBoundedTailDeclarations). Each must return what the strict, branching function returns for every float, NaN and
// infinity included: a bounded program's operands can leave the bounded range after RCP, RSQ, EXP, LOG, LIT or a
// sum of large products.
//
// There is no Cg interpreter here, so each case holds three things that are checked against each other:
//   - the strict function as C++, translated line for line from the strict Cg the production bank compiles;
//   - the branch-free function as C++, translated line for line from the text below;
//   - that text, which the test looks for verbatim in the Cg the emitter writes.
// The two C++ functions are compared bit for bit over the domain (signed zeros, denormals, both clamp edges, 2^24 and its
// neighbours, the edges of the float range, infinities, NaNs of both signs and a payload, and a dense random sample).
// The comparison tests the transformation from branches to selects; the arithmetic of exp2, log2 and the division is the
// same code on both sides. nv_add is the one exception: it is compared by NaN class (a NaN where the strict function
// gives a NaN, the strict bits everywhere else), the exactness M16-D3a's native sums have (glsl_vertex.cpp).
//
// Every NaN test of the native Cg, strict and bounded, is nv_isnan (glsl_vertex.cpp kCgNanTest): an integer compare of
// the bits, because the SGX takes an infinity for a NaN when a float is compared with itself (the GXM device fixtures,
// apps/gxm_smoke nv2a_vertex_checks.cpp). The models call cg_isnan, nv_isnan line for line.
using namespace rhi;
using namespace rhi::gxm::m17;

namespace {
namespace xt = xshader_test;

constexpr float kLow = 5.42101086242752217e-20f;                  // 2^-64
constexpr float kHigh = 18446744073709551616.0f;                  // 2^64
constexpr float kFloatMax = 3.4028234663852886e38f;
const float kNaN = std::numeric_limits<float>::quiet_NaN();
const float kInf = std::numeric_limits<float>::infinity();

// nv_special = {NaN, +inf, -inf, FLT_MAX} (nv2a_vertex_cg.h).
const float kSpecial[4] = {kNaN, kInf, -kInf, kFloatMax};

float glsl_min(float a, float b) { return b < a ? b : a; }
// kCgNanTest's nv_isnan: (floatToRawIntBits(value) & 0x7fffffff) > 0x7f800000.
bool cg_isnan(float value) {
    int32_t bits = 0;
    std::memcpy(&bits, &value, sizeof bits);
    return (bits & 0x7fffffff) > 0x7f800000;
}
float glsl_max(float a, float b) { return a < b ? b : a; }

struct Vec4 { float x, y, z, w; };

// ---- the strict functions (glsl_vertex.cpp kArithmeticHelpers, kExpHelper, kLogHelper, kLitHelper, kColourHelpers;
// ---- nv2a_vertex_cg.cpp kStrictTailDeclarations) ----

float strict_add(float left, float right) {
    if (cg_isnan(left)) return left;
    if (cg_isnan(right)) return right;
    if ((left > kSpecial[3] && right < -kSpecial[3]) || (right > kSpecial[3] && left < -kSpecial[3])) return kSpecial[0];
    return left + right;
}
float strict_mul(float left, float right) { return left == 0.0f || right == 0.0f ? 0.0f : left * right; }
float strict_rcp(float value) {
    float reciprocal = 1.0f / value;
    return value == 0.0f ? (reciprocal < 0.0f ? kSpecial[2] : kSpecial[1]) : reciprocal;
}
float strict_rcc(float value) {
    float reciprocal = strict_rcp(value);
    if (cg_isnan(reciprocal)) return reciprocal;
    bool positive = reciprocal > 0.0f || (reciprocal == 0.0f && 1.0f / reciprocal > 0.0f);
    return positive ? glsl_min(glsl_max(reciprocal, kLow), kHigh) : glsl_min(glsl_max(reciprocal, -kHigh), -kLow);
}
float strict_rsq(float value) { return strict_rcp(std::sqrt(std::fabs(value))); }
float strict_window_w(float value) {
    if (cg_isnan(value)) return value;
    bool positive = value > 0.0f || (value == 0.0f && 1.0f / value > 0.0f);
    return positive ? glsl_min(glsl_max(value, kLow), kHigh) : glsl_min(glsl_max(value, -kHigh), -kLow);
}
float strict_colour(float value) { return cg_isnan(value) ? 1.0f : glsl_min(glsl_max(value, 0.0f), 1.0f); }
Vec4 strict_exp(float value) {
    float exponential = std::exp2(value);
    if (exponential == 0.0f || exponential > kFloatMax) return {exponential, 0.0f, exponential, 1.0f};
    float integer = std::floor(value);
    return {std::exp2(integer), value - integer, exponential, 1.0f};
}
Vec4 strict_log(float value) {
    float magnitude = std::fabs(value);
    if (magnitude == 0.0f) {
        float negative_inf = -1.0f / magnitude;
        return {negative_inf, 1.0f, negative_inf, 1.0f};
    }
    if (magnitude > kFloatMax) return {magnitude, 1.0f, magnitude, 1.0f};
    if (cg_isnan(magnitude)) return {magnitude, magnitude, magnitude, 1.0f};
    float logarithm = std::log2(magnitude);
    float exponent = std::floor(logarithm);
    float mantissa = magnitude / std::exp2(exponent);
    if (mantissa < 1.0f) { exponent -= 1.0f; mantissa *= 2.0f; }
    else if (mantissa >= 2.0f) { exponent += 1.0f; mantissa *= 0.5f; }
    return {exponent, mantissa, logarithm, 1.0f};
}
Vec4 strict_lit(Vec4 value) {
    float diffuse = value.x < 0.0f ? 0.0f : value.x;
    float base = value.y < 0.0f ? 0.0f : value.y;
    float power = value.w;
    if (power < -127.99609375f) power = -127.99609375f;
    else if (power > 127.99609375f) power = 127.99609375f;
    float specular = 0.0f;
    if (diffuse > 0.0f) {
        if (power == 0.0f) specular = 1.0f;
        else if (base == 0.0f) specular = power > 0.0f ? 0.0f : 1.0f / base;
        else specular = std::exp2(strict_mul(power, std::log2(base)));
    }
    return {1.0f, diffuse, specular, 1.0f};
}

// ---- the branch-free functions, line for line from the Cg texts in kBranchFree*Text below ----

// Cg's min() of a NaN and a number is not specified, and the USSE may give either operand or the NaN. The model of
// nv_add is checked under each: IEEE minNum (the number), a NaN-propagating min, and the two select spellings of min
// with their operands in either order.
enum class MinRule { MinNum, Propagate, SelectRightFirst, SelectLeftFirst };
float cg_min(float a, float b, MinRule rule) {
    switch (rule) {
    case MinRule::MinNum: return std::fmin(a, b);
    case MinRule::Propagate: return (a != a || b != b) ? kNaN : std::fmin(a, b);
    case MinRule::SelectRightFirst: return b < a ? b : a;
    case MinRule::SelectLeftFirst: return a < b ? a : b;
    }
    return a;
}
float free_add(float left, float right, MinRule rule) {
    float sum = left + right;
    float smaller = cg_min(std::fabs(left), std::fabs(right), rule);
    float product = left * right;
    float infinite_sum = product < 0.0f ? kSpecial[0] : sum;
    return smaller > kSpecial[3] ? infinite_sum : sum;
}
float free_mul(float left, float right) {
    float product = left * right;
    float left_checked = left == 0.0f ? 0.0f : product;
    return right == 0.0f ? 0.0f : left_checked;
}
float free_rcp(float value) {
    float reciprocal = 1.0f / value;
    float at_zero = reciprocal < 0.0f ? kSpecial[2] : kSpecial[1];
    return value == 0.0f ? at_zero : reciprocal;
}
float free_rcc(float value) {
    float reciprocal = free_rcp(value);
    float sign_probe = reciprocal == 0.0f ? 1.0f / reciprocal : reciprocal;
    float magnitude = glsl_min(glsl_max(std::fabs(reciprocal), kLow), kHigh);
    float clamped = sign_probe > 0.0f ? magnitude : -magnitude;
    return cg_isnan(reciprocal) ? reciprocal : clamped;
}
float free_rsq(float value) {
    float root = std::sqrt(std::fabs(value));
    return free_rcp(root);
}
// nv_rcc and nv_window_w without the NaN pass-through, for operands the bounds prove are not NaNs.
float free_rcc_not_nan(float value) {
    float reciprocal = free_rcp(value);
    float sign_probe = reciprocal == 0.0f ? 1.0f / reciprocal : reciprocal;
    float magnitude = glsl_min(glsl_max(std::fabs(reciprocal), kLow), kHigh);
    return sign_probe > 0.0f ? magnitude : -magnitude;
}
float free_window_w_not_nan(float value) {
    float probe = value == 0.0f ? 1.0f / value : value;
    float magnitude = glsl_min(glsl_max(std::fabs(value), kLow), kHigh);
    return probe > 0.0f ? magnitude : -magnitude;
}
float free_window_w(float value) {
    float probe = value == 0.0f ? 1.0f / value : value;
    float magnitude = glsl_min(glsl_max(std::fabs(value), kLow), kHigh);
    float window = probe > 0.0f ? magnitude : -magnitude;
    return cg_isnan(value) ? value : window;
}
float free_colour(float value) {
    float clamped = glsl_min(glsl_max(value, 0.0f), 1.0f);
    return cg_isnan(value) ? 1.0f : clamped;
}
Vec4 free_exp(float value) {
    float exponential = std::exp2(value);
    float integer = std::floor(value);
    float whole = std::exp2(integer);
    float fraction = value - integer;
    bool saturated = exponential == 0.0f || exponential > kFloatMax;
    float x = saturated ? exponential : whole;
    float y = saturated ? 0.0f : fraction;
    return {x, y, exponential, 1.0f};
}
Vec4 free_log(float value) {
    float magnitude = std::fabs(value);
    float negative_inf = -1.0f / magnitude;
    float logarithm = std::log2(magnitude);
    float exponent = std::floor(logarithm);
    float mantissa = magnitude / std::exp2(exponent);
    bool low = mantissa < 1.0f;
    bool high = mantissa >= 2.0f;
    float exponent_up = exponent + 1.0f;
    float exponent_down = exponent - 1.0f;
    float exponent_high = high ? exponent_up : exponent;
    float exponent_fixed = low ? exponent_down : exponent_high;
    float mantissa_halved = mantissa * 0.5f;
    float mantissa_doubled = mantissa * 2.0f;
    float mantissa_high = high ? mantissa_halved : mantissa;
    float mantissa_fixed = low ? mantissa_doubled : mantissa_high;
    Vec4 result = {exponent_fixed, mantissa_fixed, logarithm, 1.0f};
    Vec4 not_a_number = {magnitude, magnitude, magnitude, 1.0f};
    Vec4 infinite = {magnitude, 1.0f, magnitude, 1.0f};
    Vec4 zero = {negative_inf, 1.0f, negative_inf, 1.0f};
    result = cg_isnan(magnitude) ? not_a_number : result;
    result = magnitude > kFloatMax ? infinite : result;
    return magnitude == 0.0f ? zero : result;
}
Vec4 free_lit(Vec4 value) {
    float diffuse = value.x < 0.0f ? 0.0f : value.x;
    float base = value.y < 0.0f ? 0.0f : value.y;
    float power_low = value.w < -127.99609375f ? -127.99609375f : value.w;
    float power = power_low > 127.99609375f ? 127.99609375f : power_low;
    float general = std::exp2(free_mul(power, std::log2(base)));
    float inverse_base = 1.0f / base;
    float at_zero_base = power > 0.0f ? 0.0f : inverse_base;
    float nonzero_base = base == 0.0f ? at_zero_base : general;
    float lit = power == 0.0f ? 1.0f : nonzero_base;
    float specular = diffuse > 0.0f ? lit : 0.0f;
    return {1.0f, diffuse, specular, 1.0f};
}

// ---- the Cg text of each branch-free function, as the emitter must write it ----

const char* const kBranchFreeAddText = R"(float nv_add(float left, float right) {
    float sum = left + right;
    float smaller = min(abs(left), abs(right));
    float product = left * right;
    float infinite_sum = product < 0.0 ? nv_special.x : sum;
    return smaller > nv_special.w ? infinite_sum : sum;
}
)";
const char* const kBranchFreeMulText = R"(float nv_mul(float left, float right) {
    float product = left * right;
    float left_checked = left == 0.0 ? 0.0 : product;
    return right == 0.0 ? 0.0 : left_checked;
}
)";
const char* const kBranchFreeRcpText = R"(float nv_rcp(float value) {
    float reciprocal = 1.0 / value;
    float at_zero = reciprocal < 0.0 ? nv_special.z : nv_special.y;
    return value == 0.0 ? at_zero : reciprocal;
}
)";
const char* const kBranchFreeRccText = R"(float nv_rcc(float value) {
    float reciprocal = nv_rcp(value);
    float sign_probe = reciprocal == 0.0 ? 1.0 / reciprocal : reciprocal;
    float magnitude = min(max(abs(reciprocal), 5.42101086242752217e-20), 18446744073709551616.0);
    float clamped = sign_probe > 0.0 ? magnitude : -magnitude;
    return nv_isnan(reciprocal) ? reciprocal : clamped;
}
)";
const char* const kBranchFreeRccNotNaNText = R"(float nv_rcc_not_nan(float value) {
    float reciprocal = nv_rcp(value);
    float sign_probe = reciprocal == 0.0 ? 1.0 / reciprocal : reciprocal;
    float magnitude = min(max(abs(reciprocal), 5.42101086242752217e-20), 18446744073709551616.0);
    return sign_probe > 0.0 ? magnitude : -magnitude;
}
)";
const char* const kBranchFreeWindowNotNaNText = R"(float nv_window_w(float value) {
    float probe = value == 0.0 ? 1.0 / value : value;
    float magnitude = min(max(abs(value), 5.42101086242752217e-20), 18446744073709551616.0);
    return probe > 0.0 ? magnitude : -magnitude;
}
)";
const char* const kBranchFreeRsqText = R"(float nv_rsq(float value) {
    float root = sqrt(abs(value));
    return nv_rcp(root);
}
)";
const char* const kBranchFreeWindowText = R"(float nv_window_w(float value) {
    float probe = value == 0.0 ? 1.0 / value : value;
    float magnitude = min(max(abs(value), 5.42101086242752217e-20), 18446744073709551616.0);
    float window = probe > 0.0 ? magnitude : -magnitude;
    return nv_isnan(value) ? value : window;
}
)";
const char* const kBranchFreeColourText = R"(float nv_colour(float value) {
    float clamped = min(max(value, 0.0), 1.0);
    return nv_isnan(value) ? 1.0 : clamped;
}
)";
const char* const kBranchFreeExpText = R"(float4 nv_exp(float value) {
    float exponential = exp2(value);
    float integer = floor(value);
    float whole = exp2(integer);
    float fraction = value - integer;
    bool saturated = exponential == 0.0 || exponential > 3.4028234663852886e38;
    float x = saturated ? exponential : whole;
    float y = saturated ? 0.0 : fraction;
    return float4(x, y, exponential, 1.0);
}
)";
const char* const kBranchFreeLogText = R"(float4 nv_log(float value) {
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
    float4 result = float4(exponent_fixed, mantissa_fixed, logarithm, 1.0);
    float4 not_a_number = float4(magnitude, magnitude, magnitude, 1.0);
    float4 infinite = float4(magnitude, 1.0, magnitude, 1.0);
    float4 zero = float4(negative_inf, 1.0, negative_inf, 1.0);
    result = nv_isnan(magnitude) ? not_a_number : result;
    result = magnitude > 3.4028234663852886e38 ? infinite : result;
    return magnitude == 0.0 ? zero : result;
}
)";
const char* const kBranchFreeLitText = R"(float4 nv_lit(float4 value) {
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
    return float4(1.0, diffuse, specular, 1.0);
}
)";

// ---- the domain ----

float from_bits(uint32_t bits) {
    float value;
    std::memcpy(&value, &bits, sizeof value);
    return value;
}
uint32_t to_bits(float value) {
    uint32_t bits;
    std::memcpy(&bits, &value, sizeof bits);
    return bits;
}

// The values where a rule changes, with their neighbours and negatives, then NaNs and a dense random sample.
std::vector<float> special_values() {
    const float bases[] = {0.0f, from_bits(1), from_bits(0x007FFFFF), 1.0e-40f, std::numeric_limits<float>::min(),
                           kLow, 2.0f * kLow, 1.0e-10f, 0.5f, 1.0f, 1.5f, 2.0f, 3.0f, 127.99609375f, 128.0f, 1000.0f,
                           16777215.0f, 16777216.0f, 16777217.0f, 33554432.0f, 1.0e10f, kHigh, 2.0f * kHigh,
                           std::ldexp(1.0f, 100), std::ldexp(1.0f, 127), kFloatMax};
    std::vector<float> values;
    for (const float base : bases) {
        for (const float signed_base : {base, -base}) {
            values.push_back(signed_base);
            values.push_back(std::nextafter(signed_base, kInf));
            values.push_back(std::nextafter(signed_base, -kInf));
        }
    }
    for (const float value : {kInf, -kInf, kNaN, -kNaN, from_bits(0x7F800001u), from_bits(0xFFC12345u)}) values.push_back(value);
    return values;
}

std::vector<float> random_values(size_t count, uint32_t seed) {
    std::mt19937 engine(seed);
    std::vector<float> values;
    values.reserve(count);
    std::uniform_real_distribution<float> exponent(-80.0f, 40.0f);
    for (size_t i = 0; i < count; ++i) {
        // Half of the sample is every bit pattern (uniform in the exponent, NaNs and infinities included), half is
        // log-uniform magnitudes in the range where the clamps and the large products live.
        if (i % 2 == 0) values.push_back(from_bits(engine()));
        else values.push_back((engine() & 1 ? 1.0f : -1.0f) * std::exp2(exponent(engine)));
    }
    return values;
}

std::vector<float> domain() {
    std::vector<float> values = special_values();
    const std::vector<float> random = random_values(400000, 0x17C0DEu);
    values.insert(values.end(), random.begin(), random.end());
    return values;
}

std::string bits_text(float value) {
    char text[32];
    std::snprintf(text, sizeof text, "%g (0x%08x)", static_cast<double>(value), to_bits(value));
    return text;
}

// The text of the function that starts with `signature`, through its closing "}\n" at column 0.
std::string function_text(const std::string& source, const std::string& signature) {
    const auto start = source.find(signature);
    if (start == std::string::npos) return {};
    const auto end = source.find("\n}\n", start);
    return end == std::string::npos ? std::string() : source.substr(start, end + 3 - start);
}

std::shared_ptr<const VertexProgramSnapshot> fixture_snapshot(size_t index) {
    auto programs = xt::native_fixtures();
    REQUIRE(index < programs.size());
    programs[index].code.back().final = true;
    xshader::VertexGlslLimits limits;
    limits.constants = 192; limits.relative_constants = true;
    std::string reason;
    auto shader = VertexProgramSnapshot::create(programs[index], limits, reason);
    REQUIRE_MESSAGE(bool(shader), reason);
    return shader;
}

// Bounded and strict Cg of fixture `index`: 12..18 are the ILU fixtures (MOV, RCP, RCC, RSQ, EXP, LOG, LIT).
std::string bounded_cg(size_t index) {
    return build_nv2a_vertex_cg(*fixture_snapshot(index), xshader::VertexArithmetic::Bounded, false);
}
std::string strict_cg(size_t index) {
    return build_nv2a_vertex_cg(*fixture_snapshot(index), xshader::VertexArithmetic::Strict, false);
}

template <typename Strict, typename Free>
void compare_one_argument(const char* name, Strict strict_function, Free free_function) {
    size_t compared = 0;
    for (const float value : domain()) {
        const auto expected = strict_function(value);
        const auto actual = free_function(value);
        if (to_bits(expected) != to_bits(actual)) {
            FAIL_CHECK(name << "(" << bits_text(value) << ") strict " << bits_text(expected) << ", branch-free "
                            << bits_text(actual));
            return;   // one failing value says what is wrong; the sample would print thousands
        }
        ++compared;
    }
    CHECK(compared > 400000);
}

// Bit for bit, or (nan_class) a NaN wherever the strict result is a NaN and the same bits everywhere else.
bool same_result(float expected, float actual, bool nan_class) {
    if (nan_class && std::isnan(expected)) return std::isnan(actual);
    return to_bits(expected) == to_bits(actual);
}

template <typename Strict, typename Free>
void compare_two_arguments(const char* name, Strict strict_function, Free free_function, bool nan_class = false) {
    const std::vector<float> specials = special_values();
    std::vector<std::pair<float, float>> pairs;
    for (const float left : specials)
        for (const float right : specials) pairs.emplace_back(left, right);
    const std::vector<float> random = random_values(400000, 0x2A11u);
    const std::vector<float> other = random_values(400000, 0x91B3u);
    for (size_t i = 0; i < random.size(); ++i) pairs.emplace_back(random[i], other[i]);
    // Opposite infinities, and an infinity against a value that cancels it.
    for (const float finite : random_values(2000, 3u)) {
        pairs.emplace_back(kInf, -kInf); pairs.emplace_back(-kInf, kInf);
        pairs.emplace_back(kInf, finite); pairs.emplace_back(finite, -kInf);
        pairs.emplace_back(kFloatMax, -kInf); pairs.emplace_back(kInf, -kFloatMax);
        pairs.emplace_back(finite, -finite);
    }
    for (const auto& pair : pairs) {
        const float expected = strict_function(pair.first, pair.second);
        const float actual = free_function(pair.first, pair.second);
        if (!same_result(expected, actual, nan_class)) {
            FAIL_CHECK(name << "(" << bits_text(pair.first) << ", " << bits_text(pair.second) << ") strict "
                            << bits_text(expected) << ", branch-free " << bits_text(actual));
            return;
        }
    }
    CHECK(pairs.size() > 400000);
}

template <typename Strict, typename Free>
void compare_vector_result(const char* name, Strict strict_function, Free free_function) {
    for (const float value : domain()) {
        const Vec4 expected = strict_function(value);
        const Vec4 actual = free_function(value);
        if (to_bits(expected.x) != to_bits(actual.x) || to_bits(expected.y) != to_bits(actual.y) ||
            to_bits(expected.z) != to_bits(actual.z) || to_bits(expected.w) != to_bits(actual.w)) {
            FAIL_CHECK(name << "(" << bits_text(value) << ") strict {" << bits_text(expected.x) << ", "
                            << bits_text(expected.y) << ", " << bits_text(expected.z) << "}, branch-free {"
                            << bits_text(actual.x) << ", " << bits_text(actual.y) << ", " << bits_text(actual.z) << "}");
            return;
        }
    }
}
}  // namespace

TEST_CASE("branch-free window w: the same value as the strict tail for every float") {
    compare_one_argument("nv_window_w", strict_window_w, free_window_w);
}

TEST_CASE("branch-free window w: signed zeros, both clamp edges and the infinities, spelled out") {
    // Written from the NV2A's rule (facts section 4), not from either function: a w of +0 becomes +2^-64 and -0
    // becomes -2^-64 (the sign of a zero w survives, which is why the Cg divides by it), the clamp is [2^-64, 2^64]
    // for a positive w and [-2^64, -2^-64] for a negative one, and a NaN passes through.
    CHECK(to_bits(free_window_w(0.0f)) == to_bits(kLow));
    CHECK(to_bits(free_window_w(-0.0f)) == to_bits(-kLow));
    CHECK(to_bits(free_window_w(from_bits(1))) == to_bits(kLow));        // the smallest denormal rounds up to the edge
    CHECK(to_bits(free_window_w(-from_bits(1))) == to_bits(-kLow));
    CHECK(to_bits(free_window_w(1.0e-30f)) == to_bits(kLow));
    CHECK(to_bits(free_window_w(1.0e-10f)) == to_bits(1.0e-10f));          // inside the clamp: unchanged
    CHECK(to_bits(free_window_w(kLow)) == to_bits(kLow));
    CHECK(to_bits(free_window_w(std::nextafter(kLow, 0.0f))) == to_bits(kLow));
    CHECK(to_bits(free_window_w(16777216.0f)) == to_bits(16777216.0f));  // 2^24, a bounded binding's limit
    CHECK(to_bits(free_window_w(-16777216.0f)) == to_bits(-16777216.0f));
    CHECK(to_bits(free_window_w(kHigh)) == to_bits(kHigh));
    CHECK(to_bits(free_window_w(std::nextafter(kHigh, kInf))) == to_bits(kHigh));
    CHECK(to_bits(free_window_w(-std::nextafter(kHigh, kInf))) == to_bits(-kHigh));
    CHECK(to_bits(free_window_w(kInf)) == to_bits(kHigh));
    CHECK(to_bits(free_window_w(-kInf)) == to_bits(-kHigh));
    CHECK(to_bits(free_window_w(kFloatMax)) == to_bits(kHigh));
    CHECK(std::isnan(free_window_w(kNaN)));
    CHECK(to_bits(free_window_w(from_bits(0xFFC12345u))) == 0xFFC12345u);   // the NaN itself, payload and sign
}

TEST_CASE("branch-free helpers: nv_add, nv_mul, nv_rcp, nv_rcc, nv_rsq and nv_colour equal the strict ones") {
    SUBCASE("nv_add") {
        // NaN class (see the file comment), under every reading of min() with a NaN operand.
        for (const MinRule rule : {MinRule::MinNum, MinRule::Propagate, MinRule::SelectRightFirst, MinRule::SelectLeftFirst}) {
            CAPTURE(int(rule));
            compare_two_arguments("nv_add", strict_add, [rule](float left, float right) { return free_add(left, right, rule); },
                                  true);
        }
    }
    SUBCASE("nv_mul") { compare_two_arguments("nv_mul", strict_mul, free_mul); }
    SUBCASE("nv_rcp") { compare_one_argument("nv_rcp", strict_rcp, free_rcp); }
    SUBCASE("nv_rcc") { compare_one_argument("nv_rcc", strict_rcc, free_rcc); }
    SUBCASE("nv_rsq") { compare_one_argument("nv_rsq", strict_rsq, free_rsq); }
    SUBCASE("nv_colour") { compare_one_argument("nv_colour", strict_colour, free_colour); }
}

TEST_CASE("branch-free nv_add and nv_mul: the NV2A cases, spelled out") {
    // Written from the NV2A's rules (facts section 4), not from either function: opposite infinities give a NaN, equal
    // ones their infinity, an infinity plus a finite value the infinity; a zero factor gives +0 whatever the other.
    for (const MinRule rule : {MinRule::MinNum, MinRule::Propagate, MinRule::SelectRightFirst, MinRule::SelectLeftFirst}) {
        CAPTURE(int(rule));
        CHECK(std::isnan(free_add(kInf, -kInf, rule)));
        CHECK(std::isnan(free_add(-kInf, kInf, rule)));
        CHECK(to_bits(free_add(kInf, kInf, rule)) == to_bits(kInf));
        CHECK(to_bits(free_add(-kInf, -kInf, rule)) == to_bits(-kInf));
        CHECK(to_bits(free_add(kInf, -kFloatMax, rule)) == to_bits(kInf));
        CHECK(to_bits(free_add(-kFloatMax, kInf, rule)) == to_bits(kInf));
        CHECK(to_bits(free_add(kFloatMax, kFloatMax, rule)) == to_bits(kInf));   // IEEE overflow, as the strict sum
        CHECK(to_bits(free_add(-0.0f, -0.0f, rule)) == to_bits(-0.0f));
        CHECK(to_bits(free_add(-0.0f, 0.0f, rule)) == to_bits(0.0f));
        CHECK(to_bits(free_add(1.5f, -2.0f, rule)) == to_bits(-0.5f));
        CHECK(std::isnan(free_add(kNaN, kInf, rule)));
        CHECK(std::isnan(free_add(-kInf, kNaN, rule)));
        CHECK(std::isnan(free_add(kNaN, 1.0f, rule)));
    }
    CHECK(to_bits(free_mul(0.0f, kInf)) == to_bits(0.0f));
    CHECK(to_bits(free_mul(-kInf, -0.0f)) == to_bits(0.0f));
    CHECK(to_bits(free_mul(-0.0f, 3.0f)) == to_bits(0.0f));   // +0, not the IEEE -0
    CHECK(to_bits(free_mul(kNaN, 0.0f)) == to_bits(0.0f));
    CHECK(std::isnan(free_mul(kNaN, 1.0f)));
    CHECK(to_bits(free_mul(-2.0f, 3.0f)) == to_bits(-6.0f));
}

TEST_CASE("branch-free helpers: nv_exp, nv_log and nv_lit equal the strict ones") {
    SUBCASE("nv_exp") { compare_vector_result("nv_exp", strict_exp, free_exp); }
    SUBCASE("nv_log") { compare_vector_result("nv_log", strict_log, free_log); }
    SUBCASE("nv_lit") {
        // x (diffuse), y (base) and w (power) over the domain's specials and a random sample; z is unread.
        const std::vector<float> specials = special_values();
        const std::vector<float> random = random_values(60000, 0x517u);
        std::vector<float> powers = specials;
        powers.insert(powers.end(), {-200.0f, -127.99609375f, -1.0f, 0.0f, 1.0f, 2.0f, 127.99609375f, 200.0f});
        size_t compared = 0;
        const auto check = [&](Vec4 input) {
            const Vec4 expected = strict_lit(input);
            const Vec4 actual = free_lit(input);
            if (to_bits(expected.y) != to_bits(actual.y) || to_bits(expected.z) != to_bits(actual.z)) {
                FAIL_CHECK("nv_lit({" << bits_text(input.x) << ", " << bits_text(input.y) << ", -, " << bits_text(input.w)
                                      << "}) strict specular " << bits_text(expected.z) << ", branch-free "
                                      << bits_text(actual.z));
                return false;
            }
            ++compared;
            return true;
        };
        for (const float diffuse : specials)
            for (const float base : specials)
                for (const float power : powers)
                    if (!check({diffuse, base, 0.0f, power})) return;
        for (size_t i = 0; i + 2 < random.size(); ++i)
            if (!check({random[i], random[i + 1], 0.0f, random[i + 2]})) return;
        CHECK(compared > 100000);
    }
}

TEST_CASE("branch-free helpers: the bounded Cg carries exactly the texts the C++ models are written from") {
    const std::string common = bounded_cg(1);
    const std::string exp = bounded_cg(16), log = bounded_cg(17), lit = bounded_cg(18);
    REQUIRE_FALSE(common.empty());
    struct Entry { const char* name; const std::string* source; const char* signature; const char* text; };
    const Entry entries[] = {
        {"nv_add", &common, "float nv_add(", kBranchFreeAddText},
        {"nv_mul", &common, "float nv_mul(", kBranchFreeMulText},
        {"nv_rcp", &common, "float nv_rcp(", kBranchFreeRcpText},
        {"nv_rcc", &common, "float nv_rcc(", kBranchFreeRccText},
        {"nv_rsq", &common, "float nv_rsq(", kBranchFreeRsqText},
        // Fixture 1 leaves a finite oPos.w, so its tail has no NaN test; the full tail is checked below.
        {"nv_window_w", &common, "float nv_window_w(", kBranchFreeWindowNotNaNText},
        {"nv_colour", &common, "float nv_colour(", kBranchFreeColourText},
        {"nv_exp", &exp, "float4 nv_exp(", kBranchFreeExpText},
        {"nv_log", &log, "float4 nv_log(", kBranchFreeLogText},
        {"nv_lit", &lit, "float4 nv_lit(", kBranchFreeLitText},
    };
    for (const Entry& entry : entries) {
        INFO(entry.name);
        REQUIRE_FALSE(entry.source->empty());
        CHECK(function_text(*entry.source, entry.signature) == entry.text);
    }
}

TEST_CASE("bounded Cg: native MUL, MAD and DP products are one nv_mulf4, lane for lane nv_mulf") {
    // glsl_vertex.cpp kBoundedVectorHelper: a native product of four lanes. Each lane is the scalar nv_mulf's product
    // and zero select (the compare and the select are per component), so each lane is checked against nv_mulf's model
    // bit for bit; the lanes' sums are the same scalar adds in the same order as before.
    const auto mulf = [](float left, float right) {   // kBoundedHelper's nv_mulf
        float product = left * right;
        return product == 0.0f ? 0.0f : product;
    };
    const auto mulf4_lane = [](float left, float right) {   // one component of kBoundedVectorHelper's nv_mulf4
        float product = left * right;
        bool zero = product == 0.0f;
        return zero ? 0.0f : product;
    };
    compare_two_arguments("nv_mulf4", mulf, mulf4_lane);
    const char* const vector_text = "float4 nv_mulf4(float4 left, float4 right) {\n"
                                    "    float4 product = left * right;\n"
                                    "    return product == 0.0 ? float4(0.0) : product;\n"
                                    "}\n";
    // Fixtures 1, 3, 4 and 6: MUL, MAD, DP3 and DP4 of v0 and c0 (and r12, which starts at zero), all native.
    const std::string mul = bounded_cg(1), mad = bounded_cg(3), dp3 = bounded_cg(4), dp4 = bounded_cg(6);
    CHECK(function_text(mul, "float4 nv_mulf4(") == vector_text);
    CHECK(mul.find("nv_mac.xyzw = nv_mulf4(nv_a, nv_b).xyzw;") != std::string::npos);
    CHECK(mad.find("nv_mac.xyzw = (nv_mulf4(nv_a, nv_b) + nv_c).xyzw;") != std::string::npos);
    for (const std::string* dot : {&dp3, &dp4}) {
        CHECK(dot->find("float4 nv_prod = nv_mulf4(nv_a, nv_b);\nfloat nv_dot = nv_prod.x;\n"
                        "nv_dot = nv_dot + nv_prod.y;\nnv_dot = nv_dot + nv_prod.z;\n") != std::string::npos);
    }
    CHECK(dp4.find("nv_dot = nv_dot + nv_prod.w;") != std::string::npos);
    CHECK(dp3.find("nv_prod.w") == std::string::npos);   // a DP3 sums three products
    // The strict programs and the GLSL keep their scalar text.
    CHECK(strict_cg(1).find("nv_mulf4") == std::string::npos);
}

TEST_CASE("bounded Cg: RCC and the window tail drop their NaN test where the bounds prove the operand is a number") {
    // Bit for bit the strict functions over every non-NaN float: the removed select's condition never holds there.
    std::vector<float> numbers;
    for (const float value : domain())
        if (!std::isnan(value)) numbers.push_back(value);
    REQUIRE(numbers.size() > 300000);
    for (const float value : numbers) {
        if (to_bits(strict_rcc(value)) != to_bits(free_rcc_not_nan(value))) {
            FAIL_CHECK("nv_rcc_not_nan(" << bits_text(value) << ")");
            break;
        }
    }
    for (const float value : numbers) {
        if (to_bits(strict_window_w(value)) != to_bits(free_window_w_not_nan(value))) {
            FAIL_CHECK("nv_window_w not NaN(" << bits_text(value) << ")");
            break;
        }
    }
    // Fixture 14: RCC of -v0.w, a bound input (finite); fixture 1: MUL of bound bindings into oPos (finite).
    const std::string rcc = bounded_cg(14), mul = bounded_cg(1);
    CHECK(function_text(rcc, "float nv_rcc_not_nan(") == kBranchFreeRccNotNaNText);
    CHECK(rcc.find("nv_ilu = float4(nv_rcc_not_nan(nv_c.x));") != std::string::npos);
    CHECK(rcc.find("nv_rcc(nv_c.x)") == std::string::npos);
    CHECK(function_text(mul, "float nv_window_w(") == kBranchFreeWindowNotNaNText);

    // oPos.w from a LOG may be a NaN (log of a negative input is defined, but the bounds do not follow EXP, LOG or
    // LIT), and RCC of it as well: both keep the NaN test.
    using namespace xshader;
    using namespace xshader_test::ops;
    Program program{{ilu(IluOp::Log, 1, kXYZW, v(0)), ilu_out(IluOp::Rcc, Output::T0, kXYZW, r(1, "xxxx")),
                     mac_out(MacOp::Mov, Output::Pos, kXYZW, r(1))}};
    program.code.back().final = true;
    xshader::VertexGlslLimits limits;
    limits.constants = 192; limits.relative_constants = true;
    std::string reason;
    const auto shader = VertexProgramSnapshot::create(program, limits, reason);
    REQUIRE_MESSAGE(bool(shader), reason);
    const std::string may_be_nan = build_nv2a_vertex_cg(*shader, xshader::VertexArithmetic::Bounded, false);
    CHECK(function_text(may_be_nan, "float nv_window_w(") == kBranchFreeWindowText);
    CHECK(may_be_nan.find("nv_ilu = float4(nv_rcc(nv_c.x));") != std::string::npos);
    // The strict tail and the strict RCC keep their NaN test.
    CHECK(function_text(strict_cg(14), "float nv_window_w(").find("if (nv_isnan(value)) return value;") != std::string::npos);
    CHECK(strict_cg(14).find("nv_rcc_not_nan") == std::string::npos);
}

TEST_CASE("branch-free helpers: the strict programs keep the branching helpers") {
    // The strict helpers are what the production bank's strict programs compile from, and what the GLES2 path emits
    // as GLSL; only the bounded Cg changes. The strict text must hold the early returns and short-circuit tests.
    for (const size_t index : {size_t(1), size_t(16), size_t(17), size_t(18)}) {
        const std::string cg = strict_cg(index);
        REQUIRE_FALSE(cg.empty());
        CHECK(function_text(cg, "float nv_add(").find("if (nv_isnan(left)) return left;") != std::string::npos);
        CHECK(function_text(cg, "float nv_window_w(").find("if (nv_isnan(value)) return value;") != std::string::npos);
        CHECK(function_text(cg, "float nv_rcc(").find("if (nv_isnan(reciprocal)) return reciprocal;") != std::string::npos);
    }
    CHECK(function_text(strict_cg(16), "float4 nv_exp(").find("if (exponential == 0.0") != std::string::npos);
    CHECK(function_text(strict_cg(17), "float4 nv_log(").find("if (magnitude == 0.0)") != std::string::npos);
    CHECK(function_text(strict_cg(18), "float4 nv_lit(").find("if (diffuse > 0.0)") != std::string::npos);
}

TEST_CASE("Cg NaN test: nv_isnan is true for exactly the NaNs, and both lowerings carry its text") {
    // glsl_vertex.cpp kCgNanTest. The SGX takes an infinity for a NaN when a float is compared with itself (the GXM
    // device fixtures: colours of infinities, RCC of signed zeros), so the Cg tests the bits: a NaN's, sign cleared,
    // exceed an infinity's. cg_isnan is that text in C++; it must agree with std::isnan on every float of the domain.
    for (const float value : domain()) {
        if (cg_isnan(value) != std::isnan(value)) {
            FAIL_CHECK("nv_isnan(" << bits_text(value) << ")");
            break;
        }
    }
    CHECK_FALSE(cg_isnan(kInf));
    CHECK_FALSE(cg_isnan(-kInf));
    CHECK_FALSE(cg_isnan(kFloatMax));
    CHECK_FALSE(cg_isnan(-0.0f));
    CHECK_FALSE(cg_isnan(std::numeric_limits<float>::denorm_min()));
    CHECK(cg_isnan(kNaN));
    CHECK(cg_isnan(-kNaN));
    const uint32_t payload_bits = 0xFFC00001u;   // a negative NaN with a payload
    float payload = 0.0f;
    std::memcpy(&payload, &payload_bits, sizeof payload);
    CHECK(cg_isnan(payload));
    const char* const text = "bool nv_isnan(float value) {\n"
                             "    return (floatToRawIntBits(value) & 0x7fffffff) > 0x7f800000;\n"
                             "}\n";
    CHECK(function_text(bounded_cg(1), "bool nv_isnan(") == text);
    CHECK(function_text(strict_cg(1), "bool nv_isnan(") == text);
}
