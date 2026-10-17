#include <doctest/doctest.h>
#include "gxm/m17/sampler_words.h"
#include <limits>

// M17-D8 (bias forms) and M17-D7 (mip counts, address modes, colour targets).
using namespace rhi;
using namespace rhi::gxm::m17;

TEST_CASE("GXM M17 bias classification follows D8's three rules in order") {
    const auto linear = Filter::Linear, point = Filter::Point;
    // Rule 1: zero (and negative zero), a white texture, or a one-level same-filter texture drop the bias.
    CHECK(classify_bias(0.0f, false, 4, linear, linear) == BiasForm::Dropped);
    CHECK(classify_bias(-0.0f, false, 4, linear, linear) == BiasForm::Dropped);
    CHECK(classify_bias(-0.75f, true, 4, linear, linear) == BiasForm::Dropped);
    CHECK(classify_bias(-0.75f, false, 1, linear, linear) == BiasForm::Dropped);
    CHECK(classify_bias(-0.8f, false, 1, point, point) == BiasForm::Dropped);
    // One level with different min and mag still samples with a bias that matters.
    CHECK(classify_bias(-0.75f, false, 1, point, linear) == BiasForm::ControlWord);
    // Rule 2: an exact eighth within [-3.875, +4] goes into the control word.
    CHECK(classify_bias(-0.75f, false, 4, linear, linear) == BiasForm::ControlWord);
    CHECK(classify_bias(4.0f, false, 4, linear, linear) == BiasForm::ControlWord);
    CHECK(classify_bias(-3.875f, false, 4, linear, linear) == BiasForm::ControlWord);
    CHECK(classify_bias(0.125f, false, 4, linear, linear) == BiasForm::ControlWord);
    // Rule 3: anything else is a shader bias.
    CHECK(classify_bias(-0.8f, false, 4, linear, linear) == BiasForm::ShaderBias);
    CHECK(classify_bias(4.125f, false, 4, linear, linear) == BiasForm::ShaderBias);
    CHECK(classify_bias(-4.0f, false, 4, linear, linear) == BiasForm::ShaderBias);
    CHECK(classify_bias(1000.0f, false, 4, linear, linear) == BiasForm::ShaderBias);
    CHECK(classify_bias(std::numeric_limits<float>::quiet_NaN(), false, 4, linear, linear) == BiasForm::ShaderBias);
}
TEST_CASE("GXM M17 control-word bias is bias times eight plus thirty-one") {
    CHECK(encode_lod_bias(-0.75f) == 25);
    CHECK(encode_lod_bias(4.0f) == 63);
    CHECK(encode_lod_bias(-3.875f) == 0);
    CHECK(encode_lod_bias(0.125f) == 32);
    // The neutral word for a sampler that carries no control-word bias.
    CHECK(encode_lod_bias(0.0f) == 31);
}

TEST_CASE("GXM M17 sampler words: mip counts") {
    Sampler sampler;   // linear everything, mipmaps on
    auto words = make_sampler_words(sampler, 5, false);
    CHECK(words.mip_count == 5);
    CHECK(words.mip_linear);
    // mipmaps == false: a one-level control word.
    sampler.mipmaps = false;
    words = make_sampler_words(sampler, 5, false);
    CHECK(words.mip_count == 1);
    CHECK_FALSE(words.mip_linear);
    // Mip Point: filter disabled, the supplied count kept.
    sampler = Sampler{}; sampler.mip = Filter::Point;
    words = make_sampler_words(sampler, 5, false);
    CHECK(words.mip_count == 5);
    CHECK_FALSE(words.mip_linear);
    // GLES2 compatibility samples level 0 only.
    sampler = Sampler{};
    words = make_sampler_words(sampler, 5, true);
    CHECK(words.mip_count == 1);
    CHECK_FALSE(words.mip_linear);
}
TEST_CASE("GXM M17 sampler words: filters, addressing and the bias word") {
    Sampler sampler; sampler.min = Filter::Point; sampler.mag = Filter::Linear;
    sampler.u = AddressMode::Mirror; sampler.v = AddressMode::Clamp; sampler.lod_bias = -0.75f;
    const auto words = make_sampler_words(sampler, 4, false);
    CHECK(words.min == WordFilter::Point); CHECK(words.mag == WordFilter::Linear);
    CHECK(words.u == WordAddress::Mirror); CHECK(words.v == WordAddress::Clamp);
    CHECK_FALSE(words.fold_u); CHECK_FALSE(words.fold_v);
    CHECK(words.bias_form == BiasForm::ControlWord);
    CHECK(words.lod_bias_word == 25);
    // A shader bias leaves the control word neutral.
    sampler.lod_bias = -0.8f;
    const auto shader = make_sampler_words(sampler, 4, false);
    CHECK(shader.bias_form == BiasForm::ShaderBias);
    CHECK(shader.lod_bias_word == 31);
    // A white texture drops the bias.
    CHECK(make_sampler_words(sampler, 4, false, false, true).bias_form == BiasForm::Dropped);
}
TEST_CASE("GXM M17 linear target address modes: Mirror folds in the shader and samples with CLAMP") {
    Sampler sampler; sampler.u = AddressMode::Mirror; sampler.v = AddressMode::Wrap;
    const auto words = make_sampler_words(sampler, 1, false, true);
    CHECK(words.u == WordAddress::Clamp); CHECK(words.fold_u);
    CHECK(words.v == WordAddress::Repeat); CHECK_FALSE(words.fold_v);
    CHECK(words.mip_count == 1);
    CHECK_FALSE(words.mip_linear);
    sampler.u = AddressMode::Clamp; sampler.v = AddressMode::Mirror;
    const auto swapped = make_sampler_words(sampler, 1, false, true);
    CHECK(swapped.u == WordAddress::Clamp); CHECK_FALSE(swapped.fold_u);
    CHECK(swapped.v == WordAddress::Clamp); CHECK(swapped.fold_v);
    // A swizzled texture takes Mirror natively.
    const auto native = make_sampler_words(sampler, 1, false, false);
    CHECK(native.v == WordAddress::Mirror); CHECK_FALSE(native.fold_v);
}
TEST_CASE("GXM M17 sampler words compare by value") {
    const Sampler sampler;
    CHECK(make_sampler_words(sampler, 3, false) == make_sampler_words(sampler, 3, false));
    CHECK_FALSE(make_sampler_words(sampler, 3, false) == make_sampler_words(sampler, 2, false));
}
