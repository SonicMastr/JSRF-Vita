#include "combiner_checks.h"
#include <xshader/combiner.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace {
namespace cb = xshader::combiner;
// M5 section 2.1: input bytes A,B,C,D, and output AB register in bits 4..7.
uint32_t inputs(uint32_t a, uint32_t b, uint32_t c = 0, uint32_t d = 0) {
    return a << 24 | b << 16 | c << 8 | d;
}
constexpr uint8_t kPixels[4][4] = {
    {224, 32, 80, 128}, {16, 192, 48, 224}, {64, 96, 240, 64}, {160, 48, 208, 192}};
struct Case {
    cb::Config config;
    cb::Vec4 diffuse{.75f, .5f, .25f, .5f}, specular{.25f, .125f, .375f, .25f};
    rhi::CompareFunc alpha = rhi::CompareFunc::Always;
    bool combiners = true;
    rhi::StageKey stages[2];
};
Case base() {
    Case test;
    auto& config = test.config;
    config.stage_count = 1;
    config.rgb_inputs[0] = inputs(cb::kV0, 0x20); // UNSIGNED_INVERT ZERO is one.
    config.rgb_outputs[0] = cb::kR0 << 4;
    config.alpha_inputs[0] = inputs(cb::kV0 | 16, 0x30);
    config.alpha_outputs[0] = cb::kR0 << 4;
    config.final_abcd = inputs(cb::kC0, cb::kR0, cb::kZero, cb::kC1);
    config.final_efg = inputs(0, 0, cb::kR0 | 16);
    config.final_c0 = config.final_c1 = {.5f, .5f, .5f, .5f};
    return test;
}
void copy(float* to, const cb::Vec4& from) {
    to[0] = from.r;
    to[1] = from.g;
    to[2] = from.b;
    to[3] = from.a;
}
cb::Vec4 sample(unsigned stage, float u, float v, bool linear) {
    const auto point = [&](int x, int y) {
        x = (x % 2 + 2) % 2;
        y = (y % 2 + 2) % 2;
        // Rotate each stage's synthetic image to make all four bindings observable.
        const auto& p = kPixels[(unsigned(y * 2 + x) + stage) % 4];
        return cb::Vec4{p[0] / 255.0f, p[1] / 255.0f, p[2] / 255.0f, p[3] / 255.0f};
    };
    if (!linear)
        return point(int(std::floor(u * 2)), int(std::floor(v * 2)));
    const float x = u * 2 - .5f, y = v * 2 - .5f;
    const int left = int(std::floor(x)), top = int(std::floor(y));
    const float fx = x - left, fy = y - top;
    const auto a = point(left, top), b = point(left + 1, top), c = point(left, top + 1),
               d = point(left + 1, top + 1);
    cb::Vec4 result;
    float values[4]{};
    const float av[] = {a.r, a.g, a.b, a.a}, bv[] = {b.r, b.g, b.b, b.a}, cv[] = {c.r, c.g, c.b, c.a},
                dv[] = {d.r, d.g, d.b, d.a};
    for (unsigned i = 0; i < 4; ++i)
        values[i] = (av[i] + (bv[i] - av[i]) * fx) * (1 - fy) + (cv[i] + (dv[i] - cv[i]) * fx) * fy;
    result = {values[0], values[1], values[2], values[3]};
    return result;
}
bool run(rhi::GxmDiagnosticBackend& backend, const Case& test, unsigned index, unsigned& frames,
         std::string& err, bool fullscreen = false) {
    rhi::FrameList frame;
    frame.begin_frame(2000 + frames);
    frame.begin_pass({}, {});
    rhi::DrawCall draw;
    draw.layout.stride = 112;
    draw.layout.count = 7;
    const rhi::AttribSlot slots[] = {
        rhi::AttribSlot::Position, rhi::AttribSlot::Diffuse, rhi::AttribSlot::Specular, rhi::AttribSlot::Tex0,
        rhi::AttribSlot::Tex1,     rhi::AttribSlot::Tex2,    rhi::AttribSlot::Tex3};
    for (unsigned i = 0; i < 7; ++i)
        draw.layout.attributes[i] = {slots[i], rhi::AttribType::Float4, uint16_t(i * 16)};
    draw.program.combiners = test.combiners;
    draw.program.alpha_test = test.alpha;
    draw.pixel_uniforms.alpha_ref = .5f;
    draw.program.stages[0] = test.stages[0];
    draw.program.stages[1] = test.stages[1];
    const auto& config = test.config;
    auto& uniform = draw.combiner;
    uniform.stage_count = config.stage_count;
    uniform.flags = (config.mux_msb ? uint32_t(rhi::kCombinerMuxMsb) : 0) |
                    (config.unique_c0 ? uint32_t(rhi::kCombinerUniqueC0) : 0) |
                    (config.unique_c1 ? uint32_t(rhi::kCombinerUniqueC1) : 0) |
                    (config.specular_enable ? uint32_t(rhi::kCombinerSpecular) : 0) | config.input_texture;
    std::memcpy(uniform.rgb_inputs, config.rgb_inputs, sizeof uniform.rgb_inputs);
    std::memcpy(uniform.rgb_outputs, config.rgb_outputs, sizeof uniform.rgb_outputs);
    std::memcpy(uniform.alpha_inputs, config.alpha_inputs, sizeof uniform.alpha_inputs);
    std::memcpy(uniform.alpha_outputs, config.alpha_outputs, sizeof uniform.alpha_outputs);
    std::memcpy(uniform.bump, config.bump, sizeof uniform.bump);
    for (unsigned i = 0; i < 8; ++i) {
        copy(uniform.c0[i], config.c0[i]);
        copy(uniform.c1[i], config.c1[i]);
    }
    copy(uniform.final_c0, config.final_c0);
    copy(uniform.final_c1, config.final_c1);
    copy(uniform.fog_color, config.fog_color);
    uniform.final_abcd = config.final_abcd;
    uniform.final_efg = config.final_efg;
    const bool linear = (index & 1) != 0;
    for (unsigned stage = 0; stage < 4; ++stage) {
        const auto mode = cb::texture_mode(config.texture_modes, int(stage));
        uniform.texture_modes[stage] = mode;
        if (mode != cb::kModeProject2D && mode != cb::kModeProject3D && mode != cb::kModeBumpEnvMap)
            continue;
        const auto id = 300 + index * 4 + stage;
        frame.create_texture(id, {rhi::TextureFormat::RGBA8, 2, 2, 1});
        uint8_t pixels[4][4]{};
        for (unsigned i = 0; i < 4; ++i)
            std::memcpy(pixels[i], kPixels[(i + stage) % 4], 4);
        frame.update_texture(id, 0, frame.append(pixels, sizeof pixels));
        rhi::Sampler sampler;
        sampler.min = sampler.mag = linear ? rhi::Filter::Linear : rhi::Filter::Point;
        draw.textures[stage] = {id, sampler};
        draw.program.combiner_textures |= uint8_t(1u << stage);
    }
    float uv[4][4] = {{.29f, .68f, 0, 1}, {.41f, .73f, 0, 2}, {.63f, .37f, 0, 0}, {.82f, .54f, 0, 1}};
    // Constant varyings: a small central triangle suffices for arithmetic
    // reference pixels. Full-frame throughput remains a separate game gate.
    float vertices[3][28]{};
    const float xy[3][2] = {{-.00625f, .0083333333f}, {.01875f, .0083333333f}, {-.00625f, -.025f}};
    const float full_xy[3][2] = {{-1, 1}, {3, 1}, {-1, -3}};
    for (unsigned i = 0; i < 3; ++i) {
        vertices[i][0] = fullscreen ? full_xy[i][0] : xy[i][0];
        vertices[i][1] = fullscreen ? full_xy[i][1] : xy[i][1];
        vertices[i][2] = .5f;
        vertices[i][3] = 1;
        copy(vertices[i] + 4, test.diffuse);
        copy(vertices[i] + 8, test.specular);
        std::memcpy(vertices[i] + 12, uv, sizeof uv);
    }
    if (test.alpha != rhi::CompareFunc::Always) {
        auto background = draw;
        background.program = {};
        background.textures[0] = {};
        background.textures[1] = {};
        background.textures[2] = {};
        background.textures[3] = {};
        float below[3][28]{};
        std::memcpy(below, vertices, sizeof below);
        for (auto& vertex : below) {
            vertex[4] = .05f;
            vertex[5] = .1f;
            vertex[6] = .15f;
            vertex[7] = .85f;
        }
        background.vertices = frame.append(below, sizeof below);
        background.count = 3;
        frame.draw(background);
    }
    draw.vertices = frame.append(vertices, sizeof vertices);
    draw.count = 3;
    frame.draw(draw);
    for (unsigned stage = 0; stage < 4; ++stage)
        if (draw.textures[stage].texture)
            frame.destroy_texture(draw.textures[stage].texture);
    frame.end_pass();
    frame.present();
    cb::Inputs reference;
    reference.v0 = test.diffuse;
    reference.v1 = test.specular;
    cb::stage_values(
        config, uv, [&](int stage, float u, float v) { return sample(unsigned(stage), u, v, linear); },
        reference.t);
    auto expected = cb::run(config, reference);
    if (!test.combiners) {
        expected = test.diffuse;
        const auto op = [](rhi::StageOp operation, float a, float b, float alpha) {
            switch (operation) {
            case rhi::StageOp::Modulate:
                return a * b;
            case rhi::StageOp::SelectArg1:
                return a;
            case rhi::StageOp::SelectArg2:
                return b;
            case rhi::StageOp::BlendTextureAlpha:
                return a * alpha + b * (1 - alpha);
            case rhi::StageOp::Disable:
                return b;
            }
            return 0.0f;
        };
        for (unsigned stage = 0; stage < 2; ++stage) {
            const auto& key = test.stages[stage];
            if (key.color_op == rhi::StageOp::Disable)
                break;
            const auto texel = sample(stage, uv[stage][0], uv[stage][1], linear);
            float values[] = {expected.r, expected.g, expected.b, expected.a};
            const float tex[] = {texel.r, texel.g, texel.b, texel.a};
            const float diffuse[] = {test.diffuse.r, test.diffuse.g, test.diffuse.b, test.diffuse.a};
            const auto pick = [&](rhi::StageArg arg, unsigned lane) {
                return arg == rhi::StageArg::Texture
                           ? tex[lane]
                           : (arg == rhi::StageArg::Current ? values[lane] : diffuse[lane]);
            };
            float result[4]{};
            for (unsigned lane = 0; lane < 4; ++lane) {
                const bool alpha = lane == 3;
                const auto operation = alpha ? key.alpha_op : key.color_op;
                result[lane] = operation == rhi::StageOp::Disable
                                   ? values[lane]
                                   : op(operation, pick(alpha ? key.alpha_arg1 : key.color_arg1, lane),
                                        pick(alpha ? key.alpha_arg2 : key.color_arg2, lane), texel.a);
                result[lane] = std::clamp(result[lane], 0.0f, 1.0f);
            }
            expected = {result[0], result[1], result[2], result[3]};
        }
    }
    const int value = int(std::floor(expected.a * 255 + .5f)), threshold = 128;
    bool visible = true;
    switch (test.alpha) {
    case rhi::CompareFunc::Never:
        visible = false;
        break;
    case rhi::CompareFunc::Less:
        visible = value < threshold;
        break;
    case rhi::CompareFunc::Equal:
        visible = value == threshold;
        break;
    case rhi::CompareFunc::LessEqual:
        visible = value <= threshold;
        break;
    case rhi::CompareFunc::Greater:
        visible = value > threshold;
        break;
    case rhi::CompareFunc::NotEqual:
        visible = value != threshold;
        break;
    case rhi::CompareFunc::GreaterEqual:
        visible = value >= threshold;
        break;
    case rhi::CompareFunc::Always:
        break;
    }
    if (!visible)
        expected = {.05f, .1f, .15f, .85f};
    float lanes[] = {expected.r, expected.g, expected.b, expected.a};
    // Erase producer inputs before execute; FrameList owns all geometry/images.
    std::memset(vertices, 0xa5, sizeof vertices);
    sceClibPrintf("GXM combiner case %u submit\n", index);
    const auto start = sceKernelGetProcessTimeWide();
    if (!backend.execute(frame, err))
        return false;
    sceClibPrintf("GXM combiner case %u submitted\n", index);
    frame.reset();
    ++frames;
    if (!backend.poison_completed_geometry(err))
        return false;
    uint8_t actual[4]{};
    if (!backend.read_pixel(320, 240, actual, err))
        return false;
    if (fullscreen)
        sceClibPrintf(
            "GXM full-screen combiner cost: %u stages, %llu us submit/retire/readback (not game FPS)\n",
            test.config.stage_count, static_cast<unsigned long long>(sceKernelGetProcessTimeWide() - start));
    for (unsigned lane = 0; lane < 4; ++lane) {
        const auto byte = unsigned(std::floor(lanes[lane] * 255 + .5f));
        if (std::abs(int(actual[lane]) - int(byte)) > 2) {
            err = "GXM combiner case " + std::to_string(index) + " lane " + std::to_string(lane) + ": " +
                  std::to_string(actual[lane]) + " vs " + std::to_string(byte);
            return false;
        }
    }
    return true;
}
} // namespace
bool combiner_checks(rhi::GxmDiagnosticBackend& backend, unsigned& frames, std::string& err) {
    // Two full-screen checks expose the generic shader's raster cost without
    // repeating every arithmetic case over 307,200 pixels. Timing includes
    // submission, display/retirement and readback; Razor separates GPU costs.
    auto eight = base();
    eight.config.stage_count = 8;
    for (unsigned stage = 1; stage < 8; ++stage) {
        eight.config.rgb_inputs[stage] = eight.config.rgb_inputs[0];
        eight.config.rgb_outputs[stage] = eight.config.rgb_outputs[0];
        eight.config.alpha_inputs[stage] = eight.config.alpha_inputs[0];
        eight.config.alpha_outputs[stage] = eight.config.alpha_outputs[0];
    }
    if (!run(backend, base(), 200, frames, err, true) || !run(backend, eight, 201, frames, err, true))
        return false;
    std::vector<Case> cases;
    for (unsigned mapping = 0; mapping < 8; ++mapping) {
        auto test = base();
        test.config.rgb_inputs[0] = inputs(cb::kV0 | (mapping << 5), 0x20);
        test.config.alpha_inputs[0] = inputs(cb::kV0 | 16 | (mapping << 5), 0x30);
        cases.push_back(test);
    }
    for (unsigned mapping = 0; mapping < 8; ++mapping) {
        auto test = base();
        test.config.rgb_outputs[0] |= mapping << 15;
        test.config.alpha_outputs[0] |= mapping << 15;
        cases.push_back(test);
    }
    for (unsigned flags = 0; flags < 8; ++flags) {
        auto test = base();
        test.config.rgb_inputs[0] = inputs(cb::kV0, cb::kV1, cb::kV1, 0x20);
        test.config.rgb_outputs[0] = (cb::kR0 << 8) | (flags << 12);
        cases.push_back(test);
    }
    for (unsigned blue = 0; blue < 4; ++blue) {
        auto test = base();
        test.config.rgb_inputs[0] = inputs(cb::kV0, 0x20, cb::kV1, 0x20);
        test.config.rgb_outputs[0] = (cb::kR0 << 4) | cb::kR0 | (blue << 18);
        test.config.alpha_outputs[0] = 0;
        cases.push_back(test);
    }
    for (unsigned count = 0; count <= 8; ++count)
        for (unsigned unique = 0; unique < 4; ++unique) {
            auto test = base();
            auto& cfg = test.config;
            cfg.stage_count = count;
            cfg.unique_c0 = (unique & 1) != 0;
            cfg.unique_c1 = (unique & 2) != 0;
            for (unsigned stage = 0; stage < 8; ++stage) {
                cfg.c0[stage] = {.025f * (stage + 1), .05f, .1f, .2f};
                cfg.c1[stage] = {.2f, .01f * (stage + 1), .1f, .5f};
                cfg.rgb_inputs[stage] = inputs(cb::kC0, 0x20, cb::kC1, 0x20);
                cfg.rgb_outputs[stage] = cb::kR0 << 8;
            }
            cases.push_back(test);
        }
    for (unsigned flags = 0; flags < 8; ++flags) {
        auto test = base();
        test.config.final_abcd = inputs(cb::kC0, cb::kV1R0Sum, cb::kEFProd, cb::kC1);
        test.config.final_efg = inputs(cb::kV0, cb::kV1, cb::kR0 | 16, flags << 5);
        cases.push_back(test);
    }
    for (unsigned stage = 0; stage < 4; ++stage)
        for (auto mode : {cb::kModeNone, cb::kModeProject2D, cb::kModeProject3D, cb::kModePassThru,
                          cb::kModeBumpEnvMap}) {
            auto test = base();
            auto& cfg = test.config;
            cfg.texture_modes = uint32_t(mode) << (stage * 5);
            if (mode == cb::kModeBumpEnvMap)
                for (unsigned previous = 0; previous < stage; ++previous)
                    cfg.texture_modes |= cb::kModeProject2D << (previous * 5);
            cfg.rgb_inputs[0] = inputs(cb::kT0 + stage, 0x20);
            cfg.alpha_inputs[0] = inputs((cb::kT0 + stage) | 16, 0x30);
            cfg.bump[stage][0] = .35f;
            cfg.bump[stage][1] = -.2f;
            cfg.bump[stage][2] = .1f;
            cfg.bump[stage][3] = .25f;
            cfg.input_texture = (1u << 16) | (2u << 20);
            cases.push_back(test);
        }
    for (unsigned alpha = 0; alpha < 8; ++alpha) {
        auto test = base();
        test.alpha = rhi::CompareFunc(alpha);
        cases.push_back(test);
    }
    for (auto operation : {rhi::StageOp::Modulate, rhi::StageOp::SelectArg1, rhi::StageOp::SelectArg2,
                           rhi::StageOp::BlendTextureAlpha}) {
        auto test = base();
        test.combiners = false;
        test.config.texture_modes = cb::kModeProject2D | (cb::kModeProject2D << 5);
        test.stages[0] = {rhi::StageOp::Modulate, rhi::StageArg::Texture, rhi::StageArg::Diffuse,
                          rhi::StageOp::Modulate, rhi::StageArg::Texture, rhi::StageArg::Diffuse};
        test.stages[1] = {operation, rhi::StageArg::Texture, rhi::StageArg::Current,
                          operation, rhi::StageArg::Texture, rhi::StageArg::Current};
        cases.push_back(test);
    }
    {
        auto test = base();
        test.diffuse = {-.25f, 1.25f, -.5f, .5f};
        test.config.rgb_inputs[0] = inputs(cb::kV0 | (6u << 5), 0x20);
        cases.push_back(test);
    }
    for (unsigned reg = 0; reg < 16; ++reg) {
        auto test = base();
        test.config.c0[0] = {.2f, .3f, .4f, .6f};
        test.config.c1[0] = {.7f, .6f, .5f, .2f};
        test.config.fog_color = {.15f, .35f, .55f, .9f};
        test.config.texture_modes = cb::kModePassThru | (cb::kModePassThru << 5) | (cb::kModePassThru << 10) |
                                    (cb::kModePassThru << 15);
        test.config.rgb_inputs[0] = inputs(reg, 0x20);
        test.config.alpha_inputs[0] = inputs(reg | 16, 0x30);
        cases.push_back(test);
        // Read-only/reserved destinations drop writes; mutable registers
        // remain observable through the final combiner (M5 section 2.1).
        test.config.rgb_inputs[0] = inputs(cb::kV0, 0x20);
        test.config.alpha_inputs[0] = inputs(cb::kV0 | 16, 0x30);
        test.config.rgb_outputs[0] = reg << 4;
        test.config.alpha_outputs[0] = reg << 4;
        test.config.final_abcd = inputs(cb::kC0, reg, cb::kZero, cb::kC1);
        test.config.final_efg = inputs(cb::kV0, cb::kV1, reg | 16);
        cases.push_back(test);
    }
    for (bool msb : {false, true})
        for (float alpha : {0.0f, 1.0f / 255, 127.0f / 255, 128.0f / 255, 254.0f / 255, 1.0f}) {
            auto test = base();
            test.config.stage_count = 2;
            test.diffuse.a = alpha;
            test.config.mux_msb = msb;
            test.config.rgb_inputs[1] = inputs(cb::kV0, 0x20, cb::kV1, 0x20);
            test.config.alpha_inputs[1] = inputs(cb::kV0 | 16, 0x30, cb::kV1 | 16, 0x30);
            test.config.rgb_outputs[1] = test.config.alpha_outputs[1] = (cb::kR0 << 8) | (4u << 12);
            cases.push_back(test);
        }
    for (bool specular : {false, true}) {
        auto test = base();
        test.config.final_abcd = test.config.final_efg = 0;
        test.config.specular_enable = specular;
        cases.push_back(test);
    }
    for (unsigned blue = 1; blue < 4; ++blue) {
        auto test = base();
        test.config.rgb_inputs[0] = inputs(cb::kV0, 0x20, cb::kV1, 0x20);
        test.config.rgb_outputs[0] = cb::kR0 | (cb::kR0 << 4) | (cb::kR0 << 8) | (blue << 18);
        test.config.alpha_inputs[0] = inputs(cb::kV0 | 16, 0x30, cb::kV1 | 16, 0x30);
        test.config.alpha_outputs[0] = cb::kR0 | (cb::kR0 << 4) | (cb::kR0 << 8);
        cases.push_back(test);
    }
    for (unsigned i = 0; i < cases.size(); ++i)
        if (!run(backend, cases[i], i, frames, err))
            return false;
    sceClibPrintf("GXM full combiner reference: %u cases within 2/255\n", unsigned(cases.size() + 2));
    return true;
}
