#include "diagnostic_support.h"
#include "raster_state.h"
#include <rhi/vertex_payload.h>

namespace rhi::gxm {
namespace {
bool identity_stage(const StageKey& stage) {
    const auto diffuse = [](StageOp op, StageArg a, StageArg b, bool alpha) {
        return (op == StageOp::Disable && alpha) ||
            (op == StageOp::SelectArg1 && a != StageArg::Texture) ||
            (op == StageOp::SelectArg2 && b != StageArg::Texture);
    };
    return stage.color_op == StageOp::Disable ||
        (diffuse(stage.color_op, stage.color_arg1, stage.color_arg2, false) &&
         diffuse(stage.alpha_op, stage.alpha_arg1, stage.alpha_arg2, true));
}
bool stage_valid(const StageKey& stage) {
    return unsigned(stage.color_op) <= unsigned(StageOp::BlendTextureAlpha) &&
        unsigned(stage.alpha_op) <= unsigned(StageOp::BlendTextureAlpha) &&
        unsigned(stage.color_arg1) <= unsigned(StageArg::Diffuse) &&
        unsigned(stage.color_arg2) <= unsigned(StageArg::Diffuse) &&
        unsigned(stage.alpha_arg1) <= unsigned(StageArg::Diffuse) &&
        unsigned(stage.alpha_arg2) <= unsigned(StageArg::Diffuse);
}
}
VertexLayout diagnostic_layout() {
    VertexLayout layout{};
    layout.stride = 32;
    layout.count = 2;
    layout.attributes[0] = {AttribSlot::Position, AttribType::Float4, 0};
    layout.attributes[1] = {AttribSlot::Diffuse, AttribType::Float4, 16};
    return layout;
}
VertexLayout diagnostic_textured_layout() {
    auto layout = diagnostic_layout();
    layout.stride = 48; layout.count = 3;
    layout.attributes[2] = {AttribSlot::Tex0, AttribType::Float4, 32};
    return layout;
}
VertexLayout diagnostic_combiner_layout() {
    VertexLayout layout{}; layout.stride=112; layout.count=7;
    const AttribSlot slots[] = {AttribSlot::Position,AttribSlot::Diffuse,AttribSlot::Specular,
        AttribSlot::Tex0,AttribSlot::Tex1,AttribSlot::Tex2,AttribSlot::Tex3};
    for (unsigned i=0;i<7;++i) layout.attributes[i]={slots[i],AttribType::Float4,uint16_t(i*16)};
    return layout;
}
bool full_fragment(const DrawCall& draw) {
    return draw.program.combiners || draw.program.alpha_test != CompareFunc::Always ||
        program_stage_active(draw.program,1) || draw.layout == diagnostic_combiner_layout();
}

std::string diagnostic_error(const FrameList& frame) {
    if (auto error = validate(frame); !error.empty()) return error;
    // The bring-up backend admits its entire frame before touching GXM. It
    // cannot silently ignore unsupported state as coverage grows (M16-D8).
    if (!frame.pass_count()) return "GXM diagnostic requires a render pass";
    for (size_t pass=0; pass<frame.pass_count(); ++pass)
        if (!valid_clear(frame.pass_clear(pass))) return "GXM invalid pass clear";
    for (const auto& op : frame.clears()) if (!valid_clear(op)) return "GXM invalid ordered clear";
    for (const auto& create : frame.texture_creates()) {
        const auto& d = create.desc;
        const auto format = d.usage == TextureUsage::DepthTarget ? TextureFormat::D24S8 : TextureFormat::RGBA8;
        if (unsigned(d.usage) > unsigned(TextureUsage::DepthTarget) || d.format != format || d.mip_levels != 1 ||
            d.width > 4096 || d.height > 4096)
            return "GXM diagnostic supports RGBA8 color/sample and D24S8 depth level zero only";
    }
    for (const auto& draw : frame.draws()) {
        if (diagnostic_draw_bytes(draw) > kDiagnosticSlotBytes)
            return "GXM diagnostic draw exceeds a bounded geometry slot";
        const bool textured = program_reads_texture(draw.program, 0);
        const bool native = draw.program.vertex == VertexMode::Nv2a;
        const bool full = full_fragment(draw);
        if (!native && full && !(draw.layout == diagnostic_combiner_layout()))
            return "GXM full pixel path requires both colors and four coordinate sets";
        if (!native && !full && !(draw.layout == diagnostic_textured_layout()) &&
            (textured || !(draw.layout == diagnostic_layout())))
            return "GXM diagnostic requires clip-position/diffuse vertices with optional stage zero UV";
        auto base_program = draw.program;
        if (native) base_program.vertex = VertexMode::PreTransformed;
        base_program.stages[0] = {}; base_program.stages[1] = {};
        base_program.combiners = false; base_program.combiner_textures = 0; base_program.alpha_test = CompareFunc::Always;
        if (!(base_program == ProgramKey{}) || unsigned(draw.program.alpha_test)>unsigned(CompareFunc::Always) ||
            !stage_valid(draw.program.stages[0]) || !stage_valid(draw.program.stages[1]) ||
            (!full && !textured && !identity_stage(draw.program.stages[0])))
            return "GXM diagnostic pixel program is not implemented";
        if (draw.program.combiners) {
            if (draw.combiner.stage_count>8) return "GXM combiner stage count exceeds eight";
            for (auto mode : draw.combiner.texture_modes)
                if (mode!=0 && mode!=1 && mode!=2 && mode!=4 && mode!=6)
                    return "GXM unsupported combiner texture mode";
        }
        const auto& pipeline = draw.pipeline;
        if (unsigned(pipeline.depth_func) > unsigned(CompareFunc::Always) ||
            unsigned(pipeline.stencil.func) > unsigned(CompareFunc::Always) ||
            unsigned(pipeline.stencil.fail) > unsigned(StencilOp::DecrementWrap) ||
            unsigned(pipeline.stencil.depth_fail) > unsigned(StencilOp::DecrementWrap) ||
            unsigned(pipeline.stencil.pass) > unsigned(StencilOp::DecrementWrap) ||
            unsigned(pipeline.cull) > unsigned(CullMode::Back) ||
            unsigned(pipeline.front_face) > unsigned(FrontFace::Clockwise))
            return "GXM invalid depth/stencil/cull state";
        if (pipeline.color_write_mask > 15 || (pipeline.blend_enable &&
            (unsigned(pipeline.src) > unsigned(BlendFactor::SrcAlphaSaturate) ||
             unsigned(pipeline.dst) > unsigned(BlendFactor::SrcAlphaSaturate) ||
             unsigned(pipeline.blend_op) > unsigned(BlendOp::Max))))
            return "GXM diagnostic invalid blend state";
        const auto& v = draw.viewport;
        // Persistent target dimensions are checked after resource planning.
        if (!valid_viewport(v,4096,4096)) return "GXM invalid viewport";
        for (unsigned slot = 0; slot < 4; ++slot) {
            const auto& texture = draw.textures[slot];
            if (slot && texture.texture && !full) return "GXM diagnostic supports stage zero texture bindings only";
            if (!texture.texture) continue;
            const auto& sampler = texture.sampler;
            // SDK texture.h: MIRROR requires SWIZZLED, not LINEAR storage.
            if (sampler.u == AddressMode::Mirror || sampler.v == AddressMode::Mirror ||
                unsigned(sampler.u) > unsigned(AddressMode::Clamp) || unsigned(sampler.v) > unsigned(AddressMode::Clamp) ||
                unsigned(sampler.min) > unsigned(Filter::Linear) || unsigned(sampler.mag) > unsigned(Filter::Linear) ||
                unsigned(sampler.mip) > unsigned(Filter::Linear) || sampler.lod_bias != 0)
                return "GXM diagnostic linear texture sampler is not implemented";
        }
        if (draw.prim != Prim::TriangleList && draw.prim != Prim::TriangleStrip)
            return "GXM diagnostic primitive is not implemented";
        // GXM has only indexed draws. Generated U16 indices must be exact.
        if (!draw.indices.size && uint64_t(draw.first) + draw.count > 65536)
            return "GXM diagnostic generated indices exceed U16";
    }
    return {};
}

size_t diagnostic_draw_bytes(const DrawCall& draw) {
    // Typed GXM vertex fetch can overfetch (SDK graphics guide 4.2).
    // Retain a zeroed 32-byte guard after either admitted vertex layout.
    const uint64_t size = (uint64_t(draw.vertices.size) + 15) / 16 * 16 + 32 +
        (uint64_t(draw.count) * 2 + 15) / 16 * 16;
    return size > SIZE_MAX ? SIZE_MAX : static_cast<size_t>(size);
}

std::string diagnostic_target_error(const FrameList& frame, const TexturePlan& plan) {
    if (plan.passes.size() != frame.pass_count()) return "GXM target plan pass count differs";
    size_t passes = 0, draws = 0;
    uint32_t width = 640, height = 480;
    for (const auto command : frame.commands()) {
        if (command == Command::BeginPass) {
            const auto& pass = plan.passes[passes++];
            width = pass.color ? pass.color->desc.width : 640;
            height = pass.color ? pass.color->desc.height : 480;
        } else if (command == Command::Draw) {
            const auto& draw = frame.draws()[draws++];
            if (!valid_viewport(draw.viewport,width,height)) return "GXM viewport exceeds its target";
            if (draw.program.vertex == VertexMode::Nv2a &&
                (draw.vertex_data->width() != float(width) || draw.vertex_data->height() != float(height)))
                return "GXM native target dimensions disagree with its pass";
        }
    }
    return {};
}

size_t diagnostic_geometry_bytes(const FrameList& frame) {
    uint64_t size = 0;
    for (const auto& draw : frame.draws()) size += diagnostic_draw_bytes(draw);
    // Total traffic for diagnostics; stream admission applies per draw.
    return size > SIZE_MAX ? SIZE_MAX : static_cast<size_t>(size);
}
} // namespace rhi::gxm
