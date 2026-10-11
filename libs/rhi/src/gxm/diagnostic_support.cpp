#include "diagnostic_support.h"
#include "raster_state.h"
#include "fixed_vertices.h"
#include <rhi/vertex_payload.h>
#include <cmath>
#include <cstring>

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
namespace {
VertexLayout add_point_size(VertexLayout layout, bool points) {
    if (points) {
        layout.attributes[layout.count++] = {AttribSlot::PointSize,AttribType::Float1,layout.stride};
        layout.stride += 4;
    }
    return layout;
}
bool explicit_point_size(const DrawCall& draw) {
    for (unsigned i=0;i<draw.layout.count;++i)
        if (draw.layout.attributes[i].slot==AttribSlot::PointSize) return true;
    return false;
}
bool expand_point_vertices(const DrawCall& draw) {
    return draw.prim == Prim::PointList && draw.program.vertex == VertexMode::PreTransformed &&
        !explicit_point_size(draw) && draw.layout.stride;
}
}
VertexLayout diagnostic_layout(bool points) {
    VertexLayout layout{};
    layout.stride = 32;
    layout.count = 2;
    layout.attributes[0] = {AttribSlot::Position, AttribType::Float4, 0};
    layout.attributes[1] = {AttribSlot::Diffuse, AttribType::Float4, 16};
    return add_point_size(layout,points);
}
VertexLayout diagnostic_textured_layout(bool points) {
    auto layout = diagnostic_layout();
    layout.stride = 48; layout.count = 3;
    layout.attributes[2] = {AttribSlot::Tex0, AttribType::Float4, 32};
    return add_point_size(layout,points);
}
VertexLayout diagnostic_combiner_layout(bool points) {
    VertexLayout layout{}; layout.stride=112; layout.count=7;
    const AttribSlot slots[] = {AttribSlot::Position,AttribSlot::Diffuse,AttribSlot::Specular,
        AttribSlot::Tex0,AttribSlot::Tex1,AttribSlot::Tex2,AttribSlot::Tex3};
    for (unsigned i=0;i<7;++i) layout.attributes[i]={slots[i],AttribType::Float4,uint16_t(i*16)};
    return add_point_size(layout,points);
}
uint64_t diagnostic_vertex_bytes(const DrawCall& draw) {
    if (!expand_point_vertices(draw)) return draw.vertices.size;
    return uint64_t(draw.vertices.size/draw.layout.stride) * (uint32_t(draw.layout.stride)+4);
}
void diagnostic_write_vertices(const FrameList& frame, const DrawCall& draw, uint8_t* destination) {
    const auto* source=frame.arena().data()+draw.vertices.offset;
    if (!expand_point_vertices(draw)) {
        std::memcpy(destination,source,draw.vertices.size); return;
    }
    const float one=1;
    for (size_t vertex=0;vertex<draw.vertices.size/draw.layout.stride;++vertex) {
        std::memcpy(destination,source,draw.layout.stride);
        std::memcpy(destination+draw.layout.stride,&one,4);
        source+=draw.layout.stride; destination+=draw.layout.stride+4;
    }
}
bool full_fragment(const DrawCall& draw) {
    return draw.program.combiners || draw.program.alpha_test != CompareFunc::Always ||
        program_stage_active(draw.program,1) || draw.layout == diagnostic_combiner_layout() ||
        draw.layout == diagnostic_combiner_layout(true);
}

unsigned diagnostic_uv_variant(const DrawCall& draw) {
    return (draw.program.tex_source[0]==TexSource::UV1 ? 1u : 0u) |
           (draw.program.tex_source[1]==TexSource::UV1 ? 2u : 0u);
}

std::string diagnostic_error(const FrameList& frame) {
    if (auto error = validate(frame); !error.empty()) return error;
    // The bring-up backend admits its entire frame before touching GXM. It
    // cannot silently ignore unsupported state as coverage grows (M16-D8).
    // M16 resource-only contract: a valid frame can update textures or present
    // its retained back buffer without recording a render pass.
    for (size_t pass=0; pass<frame.pass_count(); ++pass)
        if (!valid_clear(frame.pass_clear(pass))) return "GXM invalid pass clear";
    for (const auto& op : frame.clears()) if (!valid_clear(op)) return "GXM invalid ordered clear";
    for (const auto& create : frame.texture_creates()) {
        if (!valid_texture_desc(create.desc))
            return "GXM diagnostic texture descriptor is not supported";
    }
    for (const auto& draw : frame.draws()) {
        if (diagnostic_draw_bytes(draw) > kDiagnosticSlotBytes)
            return "GXM diagnostic draw exceeds a bounded geometry slot";
        const bool textured = program_reads_texture(draw.program, 0);
        const bool native = draw.program.vertex == VertexMode::Nv2a;
        const bool fixed = draw.program.vertex == VertexMode::FixedFunction;
        const bool pretransformed = draw.program.vertex == VertexMode::PreTransformed;
        const bool points = draw.prim == Prim::PointList && explicit_point_size(draw);
        const bool full = full_fragment(draw);
        if (!native && !fixed && full && !(draw.layout == diagnostic_combiner_layout(points)))
            return "GXM full pixel path requires both colors and four coordinate sets";
        if (!native && !fixed && !full && !(draw.layout == diagnostic_textured_layout(points)) &&
            (textured || !(draw.layout == diagnostic_layout(points))))
            return "GXM diagnostic requires clip-position/diffuse vertices with optional stage zero UV";
        auto base_program = draw.program;
        if (fixed) {
            VertexBindingPlan bindings; std::string reason;
            if (!fixed_vertex_binding_plan(draw.layout,bindings,reason)) return reason;
            for (auto source : draw.program.tex_source)
                if (unsigned(source)>unsigned(TexSource::CameraSpaceNormal)) return "GXM invalid fixed texgen source";
        }
        if (pretransformed)
            for (auto source : draw.program.tex_source)
                if (unsigned(source)>unsigned(TexSource::CameraSpaceNormal)) return "GXM invalid pretransformed coordinate source";
        if (fixed || native || pretransformed) {
            // M16-D3: programmable outputs come from the owned NV2A program,
            // as lower_native_vertex_draw and VertexPrograms::uniforms do.
            // Inherited fixed lighting/texgen/matrix state is not a pixel key.
            // PreTransformed selectors are handled by vertex-fetch variants;
            // its positions/colors are final, so fixed transforms stay unused.
            base_program.vertex=VertexMode::PreTransformed; base_program.lighting=false;
            base_program.tex_source[0]=base_program.tex_source[1]=TexSource::UV0;
            base_program.tex_matrix[0]=base_program.tex_matrix[1]=false;
        }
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
            if (unsigned(sampler.u) > unsigned(AddressMode::Clamp) || unsigned(sampler.v) > unsigned(AddressMode::Clamp) ||
                unsigned(sampler.min) > unsigned(Filter::Linear) || unsigned(sampler.mag) > unsigned(Filter::Linear) ||
                unsigned(sampler.mip) > unsigned(Filter::Linear) || !std::isfinite(sampler.lod_bias))
                return "GXM invalid texture sampler";
        }
        if (points) {
            uint16_t offset=0;
            for (unsigned i=0;i<draw.layout.count;++i)
                if (draw.layout.attributes[i].slot==AttribSlot::PointSize) offset=draw.layout.attributes[i].offset;
            for (size_t vertex=0;vertex<draw.vertices.size/draw.layout.stride;++vertex) {
                uint32_t bits;
                std::memcpy(&bits,frame.arena().data()+draw.vertices.offset+vertex*draw.layout.stride+offset,4);
                // Bit checks retain negative-subnormal detection under Vita
                // FPSCR.FZ, and admit either signed zero without changing it.
                const auto magnitude=bits&0x7FFFFFFFu;
                if (magnitude>=0x7F800000u || ((bits>>31) && magnitude))
                    return "GXM point size must be finite and nonnegative";
            }
        }
        // GXM has only indexed draws. Generated U16 indices must be exact.
        if (!draw.indices.size && uint64_t(draw.first) + draw.count > 65536)
            return "GXM diagnostic generated indices exceed U16";
    }
    return {};
}

uint64_t diagnostic_index_count(const DrawCall& draw) {
    // SDK context.h lists LINES but no line strip. Adjacent source vertices
    // become independent segments; degenerate segments retain their order.
    return draw.prim == Prim::LineStrip ? (draw.count ? uint64_t(draw.count - 1) * 2 : 0) : draw.count;
}

void diagnostic_write_indices(const FrameList& frame, const DrawCall& draw, uint16_t* destination) {
    const auto index = [&](uint32_t i) {
        if (!draw.indices.size) return static_cast<uint16_t>(draw.first + i);
        uint16_t value;
        // Arena offsets need not be U16 aligned. Read the prevalidated range
        // without an unaligned host dereference (Cortex-A9).
        std::memcpy(&value, frame.arena().data() + draw.indices.offset + (size_t(draw.first) + i) * 2, 2);
        return value;
    };
    if (draw.prim == Prim::LineStrip) {
        auto previous = index(0);
        for (uint32_t i = 1; i < draw.count; ++i) {
            const auto current = index(i);
            *destination++ = previous;
            *destination++ = current;
            previous = current;
        }
    } else if (draw.indices.size) {
        std::memcpy(destination, frame.arena().data() + draw.indices.offset + size_t(draw.first) * 2, size_t(draw.count) * 2);
    } else {
        for (uint32_t i = 0; i < draw.count; ++i) destination[i] = index(i);
    }
}

size_t diagnostic_draw_bytes(const DrawCall& draw) {
    // Typed GXM vertex fetch can overfetch (SDK graphics guide 4.2).
    // Retain a zeroed 32-byte guard after either admitted vertex layout.
    const uint64_t size = (diagnostic_vertex_bytes(draw) + 15) / 16 * 16 + 32 +
        (diagnostic_index_count(draw) * 2 + 15) / 16 * 16;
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
            // Graphics guide viewport/region clipping and SDK context.h:
            // SetViewport defines an affine transform, independently of the
            // color surface. BeginScene clips to the target's valid region.
            // Preserve the existing 4096 transform envelope; do not resize
            // an inherited viewport when the game binds a smaller target.
            if (!valid_viewport(draw.viewport,4096,4096)) return "GXM invalid viewport";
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
