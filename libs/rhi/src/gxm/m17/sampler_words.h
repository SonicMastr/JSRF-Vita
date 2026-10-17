#pragma once
// Texture control-word decisions of the M17 native GXM renderer (spec M17-D7, D8). Portable code: no libgxm include.
//
// The enums here are the renderer's own; the Vita-only translation unit maps them to libgxm's values. Everything the
// bank key needs (the bias form, the mirror-fold bits) comes out of the same functions that prepare the words, so the
// collector on the PC and the device cannot disagree.
#include <rhi/draw_types.h>
#include <cstdint>

namespace rhi::gxm::m17 {

// How a stage's LOD bias reaches the sampled value (M17-D8, in this order of preference).
enum class BiasForm : uint8_t {
    Dropped,       // no bias: it is 0, the stage samples the white texture, or the bound texture has one level and min == mag
    ControlWord,   // an exact eighth in [-3.875, +4]: sceGxmTextureSetLodBias(bias * 8 + 31)
    ShaderBias,    // anything else: exact tex2Dbias with the bias as a uniform, as GLES2 does
};

// M17-D8 rules 1 to 3. `bound_mip_count` is the mip count of the control word that will be bound, not the texture's
// supplied count (GXM samples partial chains, so GLES2 compatibility or mipmaps == false change it).
BiasForm classify_bias(float bias, bool white_texture, uint32_t bound_mip_count, Filter min, Filter mag);

// The control word's bias field for a ControlWord bias: bias * 8 + 31, 0..63. Any other bias (a form that carries no
// control-word bias) gets the neutral word 31, which is a bias of 0.
uint32_t encode_lod_bias(float bias);

enum class WordFilter : uint8_t { Point, Linear };
enum class WordAddress : uint8_t { Repeat, Mirror, Clamp };

// What a binding's control words hold, and the two shader bits they imply.
struct SamplerWords {
    WordFilter min = WordFilter::Linear, mag = WordFilter::Linear;
    WordAddress u = WordAddress::Repeat, v = WordAddress::Repeat;
    uint32_t mip_count = 1;              // the control word's level count
    bool mip_linear = false;             // MIP_FILTER_ENABLED; false is MIP_FILTER_DISABLED (which still selects levels)
    BiasForm bias_form = BiasForm::Dropped;
    uint32_t lod_bias_word = 31;         // bias * 8 + 31 for ControlWord, else 31
    bool fold_u = false, fold_v = false; // Mirror on a LINEAR target: the shader folds the coordinate (M17-D7)

    friend bool operator==(const SamplerWords& a, const SamplerWords& b) {
        return a.min == b.min && a.mag == b.mag && a.u == b.u && a.v == b.v && a.mip_count == b.mip_count &&
               a.mip_linear == b.mip_linear && a.bias_form == b.bias_form && a.lod_bias_word == b.lod_bias_word &&
               a.fold_u == b.fold_u && a.fold_v == b.fold_v;
    }
    friend bool operator!=(const SamplerWords& a, const SamplerWords& b) { return !(a == b); }
};

// The words for one binding.
//  - supplied_levels: the levels the texture has (1 for a colour target);
//  - compat_level0: --gxm-gles2-compat, which samples level 0 only like vitaGL's incomplete chains (count 1);
//  - linear_target: the texture is a LINEAR colour target, which takes Clamp and Repeat only: Mirror becomes Clamp
//    with the shader fold bit for that axis (the same taps and weights for a one-level image);
//  - white_texture: the stage samples the 1x1 white texture, which drops the bias.
// mipmaps == false gives one level; mip Point keeps the supplied count with the mip filter disabled; mip Linear
// enables the mip filter (only when there is more than one level).
SamplerWords make_sampler_words(const Sampler& sampler, uint32_t supplied_levels, bool compat_level0,
                                bool linear_target = false, bool white_texture = false);

} // namespace rhi::gxm::m17
