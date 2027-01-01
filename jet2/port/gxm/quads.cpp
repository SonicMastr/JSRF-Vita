#include "quads.h"

#include <cstring>

namespace jet2::gxm {
namespace {

// Internal textures sample without filtering between texels or levels and never outside the image.
gpu::Sampler quad_sampler(bool linear) {
    gpu::Sampler sampler{};
    sampler.minLinear = sampler.magLinear = linear;
    sampler.address[0] = sampler.address[1] = sampler.address[2] = gpu::ADDRESS_CLAMP;
    return sampler;
}

ShaderRef fallback(const Bank& bank, ShaderStage stage, uint64_t number) {
    ShaderRef ref;
    ref.hash = number;
    ref.stage = stage;
    ref.mask = stage == ShaderStage::kVertex ? fallback_vertex_mask(number) : 0;
    ref.fallback = true;
    ref.full = bank.find(number, stage, ShaderVariant::kFallback, ref.mask);   // Bank::open ensures it
    return ref;
}

gpu::State quad_state() {
    gpu::State state{};
    state.writeMask = 15;
    state.cull = gpu::CULL_NONE;
    state.topology = gpu::TOPOLOGY_TRIANGLE_STRIP;
    return state;
}

}  // namespace

Quads::Quads(GxmContext* context, const Bank& bank, ProgramCache& programs, SinkMemory& memory, DrawState& state,
             Bindings& bindings)
    : context_(context),
      programs_(programs),
      memory_(memory),
      state_(state),
      bindings_(bindings),
      colour_vertex_(fallback(bank, ShaderStage::kVertex, kFallbackHasColour)),
      textured_vertex_(fallback(bank, ShaderStage::kVertex, kFallbackHasTexcoord)),
      pixel_(fallback(bank, ShaderStage::kPixel, kFallbackQuadPixel)) {}

bool Quads::clear(uint32_t width, uint32_t height, const QuadRect& rect, const ClearValues& values,
                  bool depth_attached, Gaps& gaps) {
    gpu::State state = quad_state();
    state.writeMask = values.colour ? 15 : 0;   // a zero mask keeps the colour (programs.cpp fragment_patch)
    state.depthEnable = state.depthWrite = values.depth;
    state.depthFunc = 7;
    state.stencilEnable = values.stencil;
    state.stencilFunc = 7;
    state.stencilFail = state.stencilDepthFail = gpu::STENCIL_KEEP;
    state.stencilPass = gpu::STENCIL_REPLACE;
    state.stencilRead = state.stencilWrite = 255;

    // The fallback vertex program reverses the depth it is given.
    const float z = 1.0f - values.z;
    const float x[4] = {rect.x0, rect.x1, rect.x0, rect.x1}, y[4] = {rect.y0, rect.y0, rect.y1, rect.y1};
    Corner corners[4];
    for (int i = 0; i < 4; ++i)
        corners[i] = {{x[i], y[i], z, 1.0f}, {values.rgba[0], values.rgba[1], values.rgba[2], values.rgba[3]}};

    BlitSource white;
    white.words = &memory_.white_2d();
    white.identity = 1;
    return draw(width, height, corners, colour_vertex_, state, white, depth_attached, values.s, gaps);
}

bool Quads::blit(uint32_t width, uint32_t height, const QuadRect& rect, const QuadRect& uv, const BlitSource& source,
                 bool depth_attached, Gaps& gaps) {
    const float x[4] = {rect.x0, rect.x1, rect.x0, rect.x1}, y[4] = {rect.y0, rect.y0, rect.y1, rect.y1};
    const float u[4] = {uv.x0, uv.x1, uv.x0, uv.x1}, v[4] = {uv.y0, uv.y0, uv.y1, uv.y1};
    Corner corners[4];
    for (int i = 0; i < 4; ++i) corners[i] = {{x[i], y[i], 1.0f, 1.0f}, {u[i], v[i], 0.0f, 1.0f}};
    return draw(width, height, corners, textured_vertex_, quad_state(), source, depth_attached, 0, gaps);
}

bool Quads::draw(uint32_t width, uint32_t height, const Corner (&corners)[4], const ShaderRef& vertex,
                 const gpu::State& state, const BlitSource& source, bool depth_attached, uint8_t stencil_ref,
                 Gaps& gaps) {
    DrawSetup setup;
    setup.vertex = &vertex;
    setup.pixel = &pixel_;
    setup.state = &state;
    setup.stride = sizeof(Corner);
    setup.multisampled = multisampled_;
    DrawPrograms programs;
    if (!programs_.programs_for(setup, &programs)) return false;

    uint8_t* vertices = memory_.allocate(sizeof corners, 16);
    uint8_t* vertex_block = memory_.allocate(programs.vertex_buffer_bytes, 16);
    uint8_t* pixel_block = memory_.allocate(programs.pixel_buffer_bytes, 16);
    if (vertices == nullptr || vertex_block == nullptr || pixel_block == nullptr) return false;
    std::memcpy(vertices, corners, sizeof corners);
    // Block 0 of the vertex program: target = (2/width, 2/height, 1, 0); the rest zero (vertex.cg). The pixel block's
    // alpha reference stays 0, which passes everything.
    std::memset(vertex_block, 0, programs.vertex_buffer_bytes);
    const float target[4] = {2.0f / static_cast<float>(width), 2.0f / static_cast<float>(height), 1.0f, 0.0f};
    if (programs.vertex_buffer_bytes >= sizeof target) std::memcpy(vertex_block, target, sizeof target);
    std::memset(pixel_block, 0, programs.pixel_buffer_bytes);

    RECT whole{};
    whole.right = static_cast<LONG>(width);
    whole.bottom = static_cast<LONG>(height);
    state_.set_scissor(context_, whole, width, height, gaps);
    state_.apply(context_, state, depth_attached, stencil_ref, gaps);
    const float viewport[4] = {0, 0, static_cast<float>(width), static_cast<float>(height)};
    state_.set_viewport(context_, viewport);
    bindings_.programs(context_, programs.vertex, programs.fragment);
    // A depth or stencil clear has no colour to write and its program no discard, so it runs without the program.
    state_.set_fragment_off(context_, colour_unused(state) && !programs.fragment_discards_or_writes_depth);
    bindings_.stream(context_, vertices);
    if (programs.vertex_buffer_bytes != 0) bindings_.vertex_uniforms(context_, vertex_block);
    if (programs.pixel_buffer_bytes != 0) bindings_.fragment_uniforms(context_, pixel_block);
    bindings_.texture(context_, 0, source.identity, *source.words, source.facts, quad_sampler(source.linear), gaps);
    return calls::draw(context_, value::kPrimitiveTriangleStrip, value::kIndexU16, memory_.quad_indices(), 4) >= 0;
}

}  // namespace jet2::gxm
