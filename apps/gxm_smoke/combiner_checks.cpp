#include "combiner_checks.h"
#include "combiner_cases.h"
#include "gxm/combiner_bank.h"
#include <xshader/combiner.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace {
namespace cb = xshader::combiner;
using gxm_smoke::Case;
using gxm_smoke::base;
constexpr uint8_t kPixels[4][4] = {
    {224, 32, 80, 128}, {16, 192, 48, 224}, {64, 96, 240, 64}, {160, 48, 208, 192}};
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
    auto draw = gxm_smoke::combiner_draw(test);
    const auto& config = test.config;
    draw.layout.stride = 112;
    draw.layout.count = 7;
    const rhi::AttribSlot slots[] = {
        rhi::AttribSlot::Position, rhi::AttribSlot::Diffuse, rhi::AttribSlot::Specular, rhi::AttribSlot::Tex0,
        rhi::AttribSlot::Tex1,     rhi::AttribSlot::Tex2,    rhi::AttribSlot::Tex3};
    for (unsigned i = 0; i < 7; ++i)
        draw.layout.attributes[i] = {slots[i], rhi::AttribType::Float4, uint16_t(i * 16)};
    const bool linear = (index & 1) != 0;
    for (unsigned stage = 0; stage < 4; ++stage) {
        const auto mode = cb::texture_mode(config.texture_modes, int(stage));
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
    sceClibPrintf("GXM dependent eight-stage full-screen check\n");
    if (!run(backend, gxm_smoke::dependent_eight(), 202, frames, err, true)) return false;
    const auto cases = gxm_smoke::combiner_cases();
    for (unsigned i = 0; i < cases.size(); ++i)
        if (!run(backend, cases[i], i, frames, err))
            return false;
    sceClibPrintf("GXM full combiner reference: %u cases within 2/255\n", unsigned(cases.size() + 3));
    return true;
}
bool specialized_combiner_checks(rhi::GxmStreamPool pool, std::string& err) {
    const auto bank = rhi::compiled_gxm_combiner_bank();
    if (!bank.count) return true;
    const auto cases = gxm_smoke::combiner_cases();
    SceKernelFreeMemorySizeInfo before{};
    before.size = sizeof before;
    if (sceKernelGetFreeMemorySize(&before) < 0) return false;
    unsigned tested = 0;
    // New bounded contexts prevent the 32-material cache from hiding coverage
    // behind generic fallback. Partial banks remain useful for bring-up.
    for (size_t begin = 0; begin < cases.size(); begin += 24) {
        auto backend = rhi::create_gxm_diagnostic_backend(pool, {}, err, {}, bank);
        if (!backend) return false;
        unsigned frames = 0;
        for (size_t i = begin; i < std::min(begin + 24, cases.size()); ++i) {
            const auto draw = gxm_smoke::combiner_draw(cases[i]);
            if (!rhi::gxm::match_combiner_bank(bank, draw)) continue;
            // Key selection is done by the public backend; count each actual
            // specialized draw instead of inferring coverage from compilation.
            const auto before = backend->combiner_statistics().specialized_draws;
            if (!run(*backend, cases[i], unsigned(i), frames, err)) return false;
            if (backend->combiner_statistics().specialized_draws != before + 1) {
                err = "GXM fixture bank draw fell back instead of specializing";
                return false;
            }
            ++tested;
        }
    }
    SceKernelFreeMemorySizeInfo after{};
    after.size = sizeof after;
    if (sceKernelGetFreeMemorySize(&after) < 0 || before.size_user != after.size_user ||
        before.size_cdram != after.size_cdram || before.size_phycont != after.size_phycont) {
        err = "GXM specialized fixture contexts did not restore memory";
        return false;
    }
    sceClibPrintf("GXM specialized combiner reference: %u actual bank draws within 2/255\n", tested);
    return true;
}
