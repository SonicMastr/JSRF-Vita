#include "rhi/rhi.h"
#include "rhi/vertex_payload.h"
#include "index_bounds.h"

namespace rhi {
namespace {

bool inside_arena(const FrameList& frame, ArenaRange range) {
    return !range.resident && uint64_t(range.offset) + range.size <= frame.arena().size();
}

uint32_t attribute_size(AttribType type) {
    switch (type) {
        case AttribType::Float1: return 4;
        case AttribType::Float2: return 8;
        case AttribType::Float3: return 12;
        case AttribType::Float4: return 16;
        case AttribType::UByte4Norm: return 4;
    }
    return 0;
}

// Whole triangles and line segments, and enough vertices for a strip (spec M3b §4.2).
bool count_fits(Prim prim, uint32_t count) {
    switch (prim) {
        case Prim::TriangleList: return count > 0 && count % 3 == 0;
        case Prim::TriangleStrip: return count >= 3;
        case Prim::LineList: return count > 0 && count % 2 == 0;
        case Prim::LineStrip: return count >= 2;
        case Prim::PointList: return count >= 1;
    }
    return false;
}

std::string check_layout(const VertexLayout& layout) {
    if (layout.stride == 0) return "Draw with a zero vertex stride";
    if (layout.count > 8) return "Draw layout with more than 8 attributes";
    for (uint8_t i = 0; i < layout.count; ++i) {
        const VertexAttribute& a = layout.attributes[i];
        if (uint32_t(a.offset) + attribute_size(a.type) > layout.stride)
            return "Draw layout attribute past the vertex stride";
        for (uint8_t j = 0; j < i; ++j) {
            if (layout.attributes[j].slot == a.slot) return "Draw layout names an attribute slot twice";
        }
    }
    return {};
}

// Every index the draw uses must name a vertex inside its vertex range, or the GPU would read other arena bytes as
// vertices. The recorder skips such draws itself (reason "range", spec M3b §4.3); this catches a recorder bug.
// check_draw calls it only after its own checks have kept the index range inside the arena, made it whole 16-bit
// values and kept first + count inside it: indices_fit_vertices reads exactly those count * 2 bytes and no more
// (index_bounds.h, M16 index validation).
bool indices_inside_vertices(const FrameList& frame, const DrawCall& d, uint32_t largest_index) {
    const uint32_t vertex_count = d.vertices.size / d.layout.stride;
    // The producer's largest index covers every index it wrote, those the draw reads among them.
    if (largest_index != FrameList::kLargestIndexUnknown) return largest_index < vertex_count;
    const uint8_t* first_index = frame.arena().data() + d.indices.offset + size_t(d.first) * 2;
    return detail::indices_fit_vertices(first_index, d.count, vertex_count);
}

std::string check_draw(const FrameList& frame, const DrawCall& d, uint32_t largest_index) {
    const std::string layout_error = check_layout(d.layout);
    if (!layout_error.empty()) return layout_error;
    if (d.program.vertex == VertexMode::Nv2a) {
        if (!d.vertex_data) return "NV2A draw without vertex data";
        if (d.layout.count != d.vertex_data->shader().lowered().inputs.size())
            return "NV2A draw input layout disagrees with its program";
        // NV2A input locations are compacted by the immutable definition,
        // rather than the fixed shader's Position/Diffuse/Tex semantics.
        for (uint8_t i = 0; i < d.layout.count; ++i)
            if (unsigned(d.layout.attributes[i].slot) != i ||
                unsigned(d.layout.attributes[i].type) > unsigned(AttribType::UByte4Norm))
                return "NV2A draw input layout disagrees with its program";
    } else if (d.vertex_data) return "vertex payload on a fixed draw";
    if (d.vertices.size == 0) return "Draw without vertices";
    if (d.vertices.resident) {
        // Spec M18-D4.11: a resident run must lie in the memory the host registered.
        if (!in_resident_memory(d.vertices.resident, d.vertices.size)) return "Draw vertices outside resident memory";
    } else if (!inside_arena(frame, d.vertices)) {
        return "Draw vertices outside the arena";
    }
    if (!count_fits(d.prim, d.count)) return "Draw count " + std::to_string(d.count) + " does not fit its primitive";
    const uint64_t end = uint64_t(d.first) + d.count;
    if (d.indices.size != 0) {
        if (!inside_arena(frame, d.indices)) return "Draw indices outside the arena";
        if (d.indices.size % 2 != 0) return "Draw indices are not whole 16-bit values";
        if (end > d.indices.size / 2) return "Draw reads past its indices";
        if (!indices_inside_vertices(frame, d, largest_index)) return "Draw index past its vertices";
    } else if (end > d.vertices.size / d.layout.stride) {
        return "Draw reads past its vertices";
    }
    for (int stage = 0; stage < 4; ++stage) {
        if (program_reads_texture(d.program, stage) && d.textures[stage].texture == 0)
            return "Draw stage " + std::to_string(stage) + " reads a texture but binds none";
    }
    return {};
}

}  // namespace

std::string refuse_resident_vertices(const FrameList& frame, const char* backend) {
    for (const DrawCall& d : frame.draws())
        if (d.vertices.resident)
            return std::string(backend) + " cannot read resident vertices (spec M18-D4.11: --d3d-resident needs the gxm "
                                          "or null renderer)";
    return "";
}

std::string validate(const FrameList& frame) {
    const std::vector<Command>& c = frame.commands();
    if (c.empty() || c.front() != Command::BeginFrame) return "a frame must start with BeginFrame";
    bool in_pass = false;
    bool presented = false;
    // The i-th command of each kind uses the i-th record of that kind.
    size_t creates = 0, updates = 0, destroys = 0, draws = 0, passes = 0;
    for (size_t i = 1; i < c.size(); ++i) {
        if (presented) return c[i] == Command::Present ? "more than one Present" : "a command after Present";
        switch (c[i]) {
            case Command::BeginFrame: return "BeginFrame after the start";
            case Command::BeginPass: {
                if (in_pass) return "BeginPass inside a pass";
                in_pass = true;
                const Target target = frame.pass_target(passes++);
                if (target.color == 0 && target.depth != 0) return "BeginPass with a depth target but no color target";
                break;
            }
            case Command::EndPass:
                if (!in_pass) return "EndPass without BeginPass";
                in_pass = false;
                break;
            case Command::Present:
                if (in_pass) return "Present inside a pass";
                presented = true;
                break;
            case Command::CreateTexture: {
                const TextureCreate& create = frame.texture_creates()[creates++];
                if (create.id == 0) return "CreateTexture of texture id 0";
                if (create.desc.width == 0 || create.desc.height == 0 || create.desc.mip_levels == 0)
                    return "CreateTexture of texture " + std::to_string(create.id) + " with an empty size";
                break;
            }
            case Command::UpdateTexture: {
                const TextureUpdate& update = frame.texture_updates()[updates++];
                if (update.id == 0) return "UpdateTexture of texture id 0";
                if (update.data.size == 0) return "UpdateTexture without data";
                if (update.pixels) {
                    if (uint64_t(update.data.offset) + update.data.size > update.pixels->size())
                        return "UpdateTexture data outside its owned storage";
                } else if (!inside_arena(frame, update.data)) return "UpdateTexture data outside the arena";
                break;
            }
            case Command::DestroyTexture:
                if (frame.texture_destroys()[destroys++] == 0) return "DestroyTexture of texture id 0";
                break;
            case Command::Clear:
                if (!in_pass) return "Clear outside a pass";
                break;
            case Command::Draw: {
                if (!in_pass) return "Draw outside a pass";
                const std::string error = check_draw(frame, frame.draws()[draws], frame.largest_index(draws));
                ++draws;
                if (!error.empty()) return error;
                break;
            }
        }
    }
    if (!presented) return "a frame must end with Present";
    return {};
}

}  // namespace rhi
