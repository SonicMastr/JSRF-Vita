#include "smoke_scene.h"

#include <cmath>
#include <vector>

namespace smoke {
namespace {

constexpr double kPi = 3.14159265358979323846;

// The vertex every smoke draw uses: a pre-transformed clip-space position, a colour and stage 0's coordinates.
struct Vertex {
    float position[4];
    float diffuse[4];
    float uv[4];
};

rhi::VertexLayout vertex_layout() {
    rhi::VertexLayout layout;
    layout.stride = sizeof(Vertex);
    layout.count = 3;
    layout.attributes[0] = {rhi::AttribSlot::Position, rhi::AttribType::Float4, 0};
    layout.attributes[1] = {rhi::AttribSlot::Diffuse, rhi::AttribType::Float4, 16};
    layout.attributes[2] = {rhi::AttribSlot::Tex0, rhi::AttribType::Float4, 32};
    return layout;
}

Vertex vertex(float x, float y, const float rgba[4], float u, float v) {
    return Vertex{{x, y, 0.5f, 1.0f}, {rgba[0], rgba[1], rgba[2], rgba[3]}, {u, v, 0.0f, 1.0f}};
}

// A pre-transformed draw of `quad` (4 vertices: a triangle strip), with its vertices appended to `frame`.
rhi::DrawCall quad_draw(rhi::FrameList& frame, const Vertex (&quad)[4]) {
    rhi::DrawCall d;
    d.program.vertex = rhi::VertexMode::PreTransformed;
    d.layout = vertex_layout();
    d.vertices = frame.append(quad, sizeof quad);
    d.prim = rhi::Prim::TriangleStrip;
    d.count = 4;
    return d;
}

// A square of the 640x480 back buffer, from pixels (left, top) and `size` wide, in clip space: x right, y up.
void back_buffer_square(float left, float top, float size, const float rgba[4], Vertex (&quad)[4]) {
    const float x0 = left / 320.0f - 1.0f, x1 = (left + size) / 320.0f - 1.0f;
    const float y0 = 1.0f - top / 240.0f, y1 = 1.0f - (top + size) / 240.0f;
    quad[0] = vertex(x0, y0, rgba, 0, 0);
    quad[1] = vertex(x1, y0, rgba, 1, 0);
    quad[2] = vertex(x0, y1, rgba, 0, 1);
    quad[3] = vertex(x1, y1, rgba, 1, 1);
}

// Stage 0 selects one argument for colour and alpha: the vertex colour, or the texture.
void select_stage0(rhi::DrawCall& d, rhi::StageArg arg) {
    d.program.stages[0] = {rhi::StageOp::SelectArg1, arg, rhi::StageArg::Current,
                           rhi::StageOp::SelectArg1, arg, rhi::StageArg::Current};
}

rhi::ClearOp clear_to(float r, float g, float b) {
    rhi::ClearOp clear;
    clear.color = true;
    clear.rgba[0] = r;
    clear.rgba[1] = g;
    clear.rgba[2] = b;
    clear.rgba[3] = 1.0f;
    clear.depth = true;
    clear.stencil = true;
    return clear;
}

void create_textures(rhi::FrameList& f) {
    // A 2x2 checker: white and orange on the top row, orange and white below.
    const uint8_t checker[16] = {255, 255, 255, 255, 255, 128, 0, 255, 255, 128, 0, 255, 255, 255, 255, 255};
    f.create_texture(kCheckerTexture, rhi::TextureDesc{rhi::TextureFormat::RGBA8, 2, 2, 1});
    f.update_texture(kCheckerTexture, 0, f.append(checker, sizeof checker));
    f.create_texture(kTargetTexture, rhi::TextureDesc{rhi::TextureFormat::RGBA8, kTargetSize, kTargetSize, 1,
                                                      rhi::TextureUsage::ColorTarget});
    f.create_texture(kTargetDepth, rhi::TextureDesc{rhi::TextureFormat::D24S8, kTargetSize, kTargetSize, 1,
                                                    rhi::TextureUsage::DepthTarget});
}

// Pass 1: the spinning checker quad through the combiner program, into the target.
void draw_target_pass(rhi::FrameList& f, uint64_t frame_number) {
    f.begin_pass(rhi::Target{kTargetTexture, kTargetDepth}, clear_to(0.1f, 0.1f, 0.1f));
    const float angle = float(frame_number) * 0.03f;
    const float corners[4][4] = {{1, 0, 0, 1}, {0, 1, 0, 1}, {0, 0, 1, 1}, {1, 1, 0, 1}};   // rainbow
    const float uvs[4][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 1}};
    const float local[4][2] = {{-0.7f, 0.7f}, {0.7f, 0.7f}, {-0.7f, -0.7f}, {0.7f, -0.7f}};
    Vertex quad[4];
    for (int i = 0; i < 4; ++i) {
        const float x = local[i][0] * std::cos(angle) - local[i][1] * std::sin(angle);
        const float y = local[i][0] * std::sin(angle) + local[i][1] * std::cos(angle);
        quad[i] = vertex(x, y, corners[i], uvs[i][0], uvs[i][1]);
    }
    rhi::DrawCall d = quad_draw(f, quad);
    d.viewport = rhi::Viewport{0, 0, float(kTargetSize), float(kTargetSize), 0, 1};
    // The register combiners (spec M5 §2.1): stage 0's input A is T0 (register 8) and B is V0 (register 4), both
    // UNSIGNED_IDENTITY; its AB product goes to R0 (12). No final combiner, so R0 is the pixel (spec M5-D4).
    d.program.combiners = true;
    d.program.combiner_textures = 0x1;
    d.combiner.stage_count = 1;
    d.combiner.rgb_inputs[0] = (0x08u << 24) | (0x04u << 16);
    d.combiner.rgb_outputs[0] = 0x0Cu << 4;
    d.combiner.alpha_inputs[0] = (0x18u << 24) | (0x14u << 16);   // T0.a * V0.a (bit 4: the alpha channel)
    d.combiner.alpha_outputs[0] = 0x0Cu << 4;
    d.combiner.texture_modes[0] = 1;   // PROJECT2D
    d.textures[0].texture = kCheckerTexture;
    d.textures[0].sampler.min = d.textures[0].sampler.mag = rhi::Filter::Point;
    f.draw(d);
    f.end_pass();
}

}  // namespace

int button_square_x(int button) {
    return 8 + button * 40;   // 16 squares of 32 pixels, 8 apart, from x = 8: the last ends at 640
}

bool button_held(const xplat_pad_state& pad, int button) {
    if (button < 8) return (pad.buttons >> button & 1) != 0;   // XPLAT_PAD_DPAD_UP is bit 0 ... RIGHT_THUMB bit 7
    return pad.analog[button - 8] > 85;                         // a third of 255
}

void button_color(int button, uint8_t rgb[3]) {
    // Distinct, bright colours: the hue steps round the colour wheel in 16 steps, as bytes of 0, 128 or 255.
    static const uint8_t kColors[kButtonCount][3] = {
        {255, 0, 0},   {255, 128, 0}, {255, 255, 0}, {128, 255, 0}, {0, 255, 0},   {0, 255, 128},
        {0, 255, 255}, {0, 128, 255}, {0, 0, 255},   {128, 0, 255}, {255, 0, 255}, {255, 0, 128},
        {255, 255, 255}, {255, 128, 128}, {128, 255, 128}, {128, 128, 255}};
    for (int i = 0; i < 3; ++i) rgb[i] = kColors[button][i];
}

rhi::FrameList build_frame(uint64_t frame_number, const xplat_pad_state& pad) {
    rhi::FrameList f;
    f.begin_frame(frame_number);
    if (frame_number == 1) create_textures(f);
    draw_target_pass(f, frame_number);

    f.begin_pass(rhi::Target::Backbuffer, clear_to(0.0f, 0.0f, 64.0f / 255.0f));
    const float white[4] = {1, 1, 1, 1};
    Vertex quad[4];
    back_buffer_square(192, 112, 256, white, quad);   // the target, sampled back in the middle
    rhi::DrawCall target = quad_draw(f, quad);
    select_stage0(target, rhi::StageArg::Texture);
    target.textures[0].texture = kTargetTexture;
    f.draw(target);

    for (int button = 0; button < kButtonCount; ++button) {
        uint8_t rgb[3] = {64, 64, 64};
        if (button_held(pad, button)) button_color(button, rgb);
        const float rgba[4] = {rgb[0] / 255.0f, rgb[1] / 255.0f, rgb[2] / 255.0f, 1.0f};
        back_buffer_square(float(button_square_x(button)), float(kButtonSquareY), float(kSquare), rgba, quad);
        rhi::DrawCall square = quad_draw(f, quad);
        select_stage0(square, rhi::StageArg::Diffuse);
        f.draw(square);
    }

    // The left stick: a 16-pixel white square around (96, 240), moved up to 64 pixels each way (Y up is positive).
    const float stick_x = 88.0f + 64.0f * float(pad.thumb_lx) / 32768.0f;
    const float stick_y = 232.0f - 64.0f * float(pad.thumb_ly) / 32768.0f;
    back_buffer_square(stick_x, stick_y, 16, white, quad);
    rhi::DrawCall stick = quad_draw(f, quad);
    select_stage0(stick, rhi::StageArg::Diffuse);
    f.draw(stick);
    f.end_pass();
    f.present();
    return f;
}

void fill_tone(int16_t* samples, uint32_t frames, uint32_t rate, double& phase) {
    const double step = 440.0 / double(rate);   // cycles per frame
    const double amplitude = 32767.0 / 4.0;
    for (uint32_t i = 0; i < frames; ++i) {
        const auto value = int16_t(std::lround(amplitude * std::sin(2.0 * kPi * phase)));
        samples[2 * i] = value;
        samples[2 * i + 1] = value;
        phase += step;
        if (phase >= 1.0) phase -= 1.0;
    }
}

}  // namespace smoke
