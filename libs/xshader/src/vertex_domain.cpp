#include "xshader/vertex_domain.h"
#include "xshader/vertex_math.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace xshader {
namespace {
using Range = VertexRange;
using Vector = VertexRange4;
constexpr float kHeadroom = std::numeric_limits<float>::max() / 4;

// Conservative admission, not another shader interpreter: round bounds
// outwards after float32 operations. Extra overflow headroom protects special
// function approximations; M16 driver/image qualification is still required.
struct Bounds {
    bool valid = true;
    Range rounded(double lower, double upper, bool approximate = false) {
        if (!std::isfinite(lower) || !std::isfinite(upper) || lower > upper ||
            lower < -kHeadroom || upper > kHeadroom) {
            valid = false; return {};
        }
        float lo = float(lower), hi = float(upper);
        if (double(lo) > lower) lo = std::nextafter(lo, -std::numeric_limits<float>::infinity());
        if (double(hi) < upper) hi = std::nextafter(hi, std::numeric_limits<float>::infinity());
        if (approximate) for (unsigned i = 0; i < 4; ++i) {
            lo = std::nextafter(lo, -std::numeric_limits<float>::infinity());
            hi = std::nextafter(hi, std::numeric_limits<float>::infinity());
        }
        return {lo,hi};
    }
    Range add(Range a, Range b) { return rounded(double(a.lower)+b.lower,double(a.upper)+b.upper); }
    Range multiply(Range a, Range b) {
        const double products[] = {double(a.lower)*b.lower,double(a.lower)*b.upper,
                                   double(a.upper)*b.lower,double(a.upper)*b.upper};
        return rounded(*std::min_element(products,products+4),*std::max_element(products,products+4));
    }
    Range square(Range a) {
        const double lo = double(a.lower)*a.lower, hi = double(a.upper)*a.upper;
        return rounded(a.lower <= 0 && a.upper >= 0 ? 0 : std::min(lo,hi),std::max(lo,hi));
    }
};
Range magnitude(Range a) {
    return {a.lower <= 0 && a.upper >= 0 ? 0 : std::min(std::fabs(a.lower),std::fabs(a.upper)),
            std::max(std::fabs(a.lower),std::fabs(a.upper))};
}
Range unite(Range a, Range b) { return {std::min(a.lower,b.lower),std::max(a.upper,b.upper)}; }
bool same_source(const Source& a, const Source& b) {
    if (a.type != b.type || a.negate != b.negate || (a.type == RegType::Temp && a.index != b.index)) return false;
    for (unsigned lane = 0; lane < 4; ++lane) if (a.swizzle[lane] != b.swizzle[lane]) return false;
    return true;
}
Vector fetch(const Source& source, const Instruction& ins, const std::array<Vector,13>& temps,
             const VertexInputRanges& inputs, const VertexConstantRanges& constants,
             int address_lower, int address_upper) {
    Vector raw{};
    switch (source.type) {
    case RegType::Temp: raw = temps[source.index]; break;
    case RegType::Input: raw = inputs[ins.input_index]; break;
    case RegType::Constant: {
        const int lo = ins.constant_index + 96 + (ins.relative ? address_lower : 0);
        const int hi = ins.constant_index + 96 + (ins.relative ? address_upper : 0);
        bool first = true;
        for (int slot = std::max(0,lo); slot <= std::min(191,hi); ++slot) {
            for (unsigned lane = 0; lane < 4; ++lane)
                raw[lane] = first ? constants[size_t(slot)][lane] : unite(raw[lane],constants[size_t(slot)][lane]);
            first = false;
        }
        if (lo < 0 || hi > 191) for (auto& lane : raw) lane = unite(lane,{});
        break;
    }
    }
    Vector result{};
    for (unsigned lane = 0; lane < 4; ++lane) {
        const auto value = raw[source.swizzle[lane]];
        result[lane] = source.negate ? Range{-value.upper,-value.lower} : value;
    }
    return result;
}
void write(Vector& destination, const Vector& value, uint8_t mask) {
    for (unsigned lane = 0; lane < 4; ++lane) if (mask & (8 >> lane)) destination[lane] = value[lane];
}
bool subnormal_endpoint(float value) {
    uint32_t bits;
    std::memcpy(&bits,&value,sizeof(bits));
    const auto magnitude = bits & 0x7FFFFFFFu;
    return magnitude != 0 && magnitude < 0x00800000u;
}
Range comparison(MacOp op, Range a, Range b) {
    // M16 comparison enclosure: separated finite ranges determine the boolean.
    // Subnormal endpoints can become zero on a GPU or an FZ host. Classify
    // their bits before comparing, and retain both outcomes in that case.
    if (subnormal_endpoint(a.lower) || subnormal_endpoint(a.upper) ||
        subnormal_endpoint(b.lower) || subnormal_endpoint(b.upper)) return {0,1};
    if (a.upper < b.lower) return op == MacOp::Slt ? Range{1,1} : Range{};
    if (a.lower >= b.upper) return op == MacOp::Sge ? Range{1,1} : Range{};
    return {0,1};
}
Vector mac_result(const Instruction& ins, const Vector& a, const Vector& b, const Vector& c, Bounds& bounds) {
    Vector result{};
    if (ins.mac == MacOp::Dp3 || ins.mac == MacOp::Dp4 || ins.mac == MacOp::Dph) {
        const unsigned count = ins.mac == MacOp::Dp4 ? 4 : 3;
        // Retain DP3(v,v)'s nonnegative result for normalizations. Treating
        // these identical operands as independent intervals loses that fact.
        const bool square = same_source(ins.a,ins.b);
        auto sum = square ? bounds.square(a[0]) : bounds.multiply(a[0],b[0]);
        for (unsigned lane = 1; lane < count; ++lane)
            sum = bounds.add(sum,square ? bounds.square(a[lane]) : bounds.multiply(a[lane],b[lane]));
        if (ins.mac == MacOp::Dph) sum = bounds.add(sum,b[3]);
        result.fill(sum); return result;
    }
    if (ins.mac == MacOp::Dst) return {{{1,1},bounds.multiply(a[1],b[1]),a[2],b[3]}};
    for (unsigned lane = 0; lane < 4; ++lane) {
        switch (ins.mac) {
        case MacOp::Mov: result[lane] = a[lane]; break;
        case MacOp::Mul: result[lane] = bounds.multiply(a[lane],b[lane]); break;
        case MacOp::Add: result[lane] = bounds.add(a[lane],c[lane]); break;
        case MacOp::Mad: result[lane] = bounds.add(bounds.multiply(a[lane],b[lane]),c[lane]); break;
        case MacOp::Min: result[lane] = {std::min(a[lane].lower,b[lane].lower),std::min(a[lane].upper,b[lane].upper)}; break;
        case MacOp::Max: result[lane] = {std::max(a[lane].lower,b[lane].lower),std::max(a[lane].upper,b[lane].upper)}; break;
        case MacOp::Slt: case MacOp::Sge: result[lane] = comparison(ins.mac,a[lane],b[lane]); break;
        default: break;
        }
    }
    return result;
}
Vector ilu_result(IluOp op, const Vector& c, Bounds& bounds, const VertexDomainOptions& options) {
    Vector result{};
    switch (op) {
    case IluOp::Nop: return result;
    case IluOp::Mov: return c;
    case IluOp::Rcp: case IluOp::Rcc: case IluOp::Rsq: {
        auto value = c[0];
        if (op == IluOp::Rsq) value = magnitude(value);
        if (op == IluOp::Rcc && options.clamped_reciprocal_zero &&
            value.lower <= 0 && value.upper >= 0) {
            // M3b facts §4 RCC: both signed infinities clamp to +/-2^64.
            // Qualified strict drivers therefore have a finite enclosure even
            // across zero. Preserve both signs; later operations still validate.
            result.fill(bounds.rounded(-0x1p64f,0x1p64f));
            return result;
        }
        // GPU flush-to-zero can turn a subnormal divisor/root into zero.
        // A finite reciprocal range alone cannot qualify that domain.
        if ((value.lower <= 0 && value.upper >= 0) || magnitude(value).lower < std::numeric_limits<float>::min()) {
            bounds.valid = false; return result;
        }
        auto reciprocal = op == IluOp::Rsq ?
            bounds.rounded(1/std::sqrt(double(value.upper)),1/std::sqrt(double(value.lower)),true) :
            bounds.rounded(1/double(value.upper),1/double(value.lower),true);
        if (op == IluOp::Rcc) reciprocal = {detail::clamp_away_zero_inf(reciprocal.lower),
                                           detail::clamp_away_zero_inf(reciprocal.upper)};
        result.fill(reciprocal); return result;
    }
    case IluOp::Exp: {
        // Keep overflow/underflow branches on CPU until separately qualified.
        if (c[0].lower < -126 || c[0].upper > 126) { bounds.valid = false; return result; }
        result[0] = bounds.rounded(std::exp2(std::floor(double(c[0].lower))),std::exp2(std::floor(double(c[0].upper))),true);
        result[1] = {0,1};
        result[2] = bounds.rounded(std::exp2(double(c[0].lower)),std::exp2(double(c[0].upper)),true);
        result[3] = {1,1}; return result;
    }
    case IluOp::Log: {
        const auto value = magnitude(c[0]);
        if (value.lower < std::numeric_limits<float>::min()) { bounds.valid = false; return result; }
        result[0] = {-149,127}; result[1] = {1,2};
        result[2] = bounds.rounded(std::log2(double(value.lower)),std::log2(double(value.upper)),true);
        result[3] = {1,1}; return result;
    }
    case IluOp::Lit: {
        const Range diffuse{std::max(0.0f,c[0].lower),std::max(0.0f,c[0].upper)};
        result = {{{1,1},diffuse,{}, {1,1}}};
        if (diffuse.upper <= 0) return result; // inactive branch never evaluates power
        const Range base{std::max(0.0f,c[1].lower),std::max(0.0f,c[1].upper)};
        constexpr float limit = 127.99609375f; // NV_vertex_program 2.14.1.10.17
        const Range power{std::clamp(c[3].lower,-limit,limit),std::clamp(c[3].upper,-limit,limit)};
        if (power.lower == 0 && power.upper == 0) result[2] = {1,1};
        else if (base.upper == 0 && power.lower > 0) result[2] = {};
        else {
            if (base.lower < std::numeric_limits<float>::min()) { bounds.valid = false; return result; }
            const auto logarithm = bounds.rounded(std::log2(double(base.lower)),std::log2(double(base.upper)),true);
            const auto exponent = bounds.multiply(power,logarithm);
            if (exponent.lower < -126 || exponent.upper > 126) { bounds.valid = false; return result; }
            result[2] = bounds.rounded(std::exp2(double(exponent.lower)),std::exp2(double(exponent.upper)),true);
        }
        if (diffuse.lower <= 0) result[2] = unite(result[2],{});
        return result;
    }
    }
    bounds.valid = false; return result;
}
bool source_valid(const Source& s) {
    if (unsigned(s.type) > unsigned(RegType::Constant) || (s.type == RegType::Temp && s.index >= 13)) return false;
    for (auto lane : s.swizzle) if (lane >= 4) return false;
    return true;
}
} // namespace

bool vertex_intermediates_supported(const Program& program, const VertexInputRanges& inputs,
                                   const VertexConstantRanges& constants, std::string& reason,
                                   bool require_nonnegative_point_size) {
    VertexDomainOptions options;
    options.require_nonnegative_point_size = require_nonnegative_point_size;
    return vertex_intermediates_supported(program,inputs,constants,reason,options);
}

bool vertex_intermediates_supported(const Program& program, const VertexInputRanges& inputs,
                                   const VertexConstantRanges& constants, std::string& reason,
                                   const VertexDomainOptions& options) {
    reason.clear();
    Bounds bounds;
    std::array<Vector,13> temps{};
    temps[12][3] = {1,1}; // r12 aliases oPos, facts sections 3/4
    Range point_size{}; // NV2A oPts defaults to zero; M16 point-output contract.
    int address_lower = 0, address_upper = 0;
    for (size_t index = 0; index < program.code.size(); ++index) {
        const auto& ins = program.code[index];
        if (unsigned(ins.mac) > unsigned(MacOp::Arl) || unsigned(ins.ilu) > unsigned(IluOp::Lit) ||
            ins.mac_temp >= 13 || ins.input_index >= 16 || ins.constant_index < -96 || ins.constant_index > 95 ||
            !source_valid(ins.a) || !source_valid(ins.b) || !source_valid(ins.c)) {
            reason = "invalid vertex intermediate program"; return false;
        }
        Vector a{},b{},c{};
        // M16 admission: unused operands are zero and already inside the domain.
        // Check fetched sources by reference, including temps: outward rounding
        // can put a previous result beyond the headroom on its next use.
        const auto checked_fetch = [&](const Source& source) {
            auto vector = fetch(source,ins,temps,inputs,constants,address_lower,address_upper);
            // Fetched endpoints are already float32. rounded() cannot change
            // them, so validate directly without double conversions or copies.
            for (const auto& value : vector)
                if (!std::isfinite(value.lower) || !std::isfinite(value.upper) ||
                    value.lower > value.upper || value.lower < -kHeadroom || value.upper > kHeadroom)
                    bounds.valid = false;
            return vector;
        };
        if (ins.mac != MacOp::Nop) a = checked_fetch(ins.a);
        if (detail::mac_reads_b(ins.mac)) b = checked_fetch(ins.b);
        if (detail::mac_reads_c(ins.mac) || ins.ilu != IluOp::Nop) c = checked_fetch(ins.c);
        // Both units read before ARL or temp writes (facts section 4).
        // Only oPos/r12 outputs can feed later source operands.
        const auto mac = mac_result(ins,a,b,c,bounds);
        const auto ilu = ilu_result(ins.ilu,c,bounds,options);
        if (!bounds.valid) {
            reason = "vertex intermediate range requires CPU fallback at instruction " + std::to_string(index);
            return false;
        }
        const bool paired = ins.mac != MacOp::Nop && ins.ilu != IluOp::Nop;
        if (ins.ilu != IluOp::Nop) write(temps[paired ? 1 : ins.mac_temp],ilu,ins.ilu_temp_mask);
        if (ins.mac == MacOp::Arl) {
            address_lower = detail::address_register(a[0].lower);
            address_upper = detail::address_register(a[0].upper);
        } else if (ins.mac != MacOp::Nop && !(paired && ins.mac_temp == 1)) write(temps[ins.mac_temp],mac,ins.mac_temp_mask);
        if (ins.output == Output::Pos) write(temps[12],ins.output_from_ilu ? ilu : mac,ins.output_mask);
        if (options.require_nonnegative_point_size && ins.output == Output::Pts && (ins.output_mask & 8))
            point_size = (ins.output_from_ilu ? ilu : mac)[0];
        if (ins.final) {
            if (options.require_nonnegative_point_size && point_size.lower < 0) {
                reason = "vertex point-size range requires CPU fallback"; return false;
            }
            return true;
        }
    }
    reason = "vertex intermediate program has no END"; return false;
}
} // namespace xshader
