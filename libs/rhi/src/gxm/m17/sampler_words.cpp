#include "sampler_words.h"

namespace rhi::gxm::m17 {
namespace {
// The control word's bias field is 6 bits around a centre of 31; one unit is an eighth of a level (M17-D8 rule 2).
constexpr float kControlWordMin = -3.875f;   // (0 - 31) / 8
constexpr float kControlWordMax = 4.0f;      // (63 - 31) / 8
constexpr uint32_t kControlWordCentre = 31;

WordFilter word_filter(Filter filter) { return filter == Filter::Linear ? WordFilter::Linear : WordFilter::Point; }

// Address modes of a swizzled texture are all native.
WordAddress swizzled_address(AddressMode mode) {
    switch (mode) {
    case AddressMode::Wrap: return WordAddress::Repeat;
    case AddressMode::Mirror: return WordAddress::Mirror;
    case AddressMode::Clamp: return WordAddress::Clamp;
    }
    return WordAddress::Repeat;
}
// A LINEAR target has no MIRROR: Mirror is CLAMP plus a shader fold (M17-D7).
WordAddress linear_address(AddressMode mode, bool& fold) {
    fold = mode == AddressMode::Mirror;
    return mode == AddressMode::Wrap ? WordAddress::Repeat : WordAddress::Clamp;
}
}

BiasForm classify_bias(float bias, bool white_texture, uint32_t bound_mip_count, Filter min, Filter mag) {
    // Rule 1. `bias == 0` is also true for -0.
    if (bias == 0.0f || white_texture || (bound_mip_count == 1 && min == mag)) return BiasForm::Dropped;
    // Rule 2. A NaN fails the range test; the range keeps the product exact in a float.
    if (bias >= kControlWordMin && bias <= kControlWordMax) {
        const float eighths = bias * 8.0f;
        if (eighths == float(int(eighths))) return BiasForm::ControlWord;
    }
    return BiasForm::ShaderBias;   // Rule 3
}

uint32_t encode_lod_bias(float bias) {
    if (!(bias >= kControlWordMin && bias <= kControlWordMax)) return kControlWordCentre;
    const float eighths = bias * 8.0f;
    if (eighths != float(int(eighths))) return kControlWordCentre;
    return uint32_t(int(eighths) + int(kControlWordCentre));
}

SamplerWords make_sampler_words(const Sampler& sampler, uint32_t supplied_levels, bool compat_level0,
                                bool linear_target, bool white_texture) {
    SamplerWords words;
    words.min = word_filter(sampler.min);
    words.mag = word_filter(sampler.mag);
    words.mip_count = (!sampler.mipmaps || compat_level0 || linear_target || supplied_levels == 0) ? 1 : supplied_levels;
    words.mip_linear = words.mip_count > 1 && sampler.mip == Filter::Linear;
    if (linear_target) {
        words.u = linear_address(sampler.u, words.fold_u);
        words.v = linear_address(sampler.v, words.fold_v);
    } else {
        words.u = swizzled_address(sampler.u);
        words.v = swizzled_address(sampler.v);
    }
    words.bias_form = classify_bias(sampler.lod_bias, white_texture, words.mip_count, sampler.min, sampler.mag);
    words.lod_bias_word = words.bias_form == BiasForm::ControlWord ? encode_lod_bias(sampler.lod_bias) : kControlWordCentre;
    return words;
}

} // namespace rhi::gxm::m17
