#include "sink_resources.h"

#include <vector>

#include "present.h"
#include "texture_data.h"

namespace jet2::gxm {
namespace {

bool is_power_of_two(uint32_t value) { return value != 0 && (value & (value - 1)) == 0; }

// The SubData entries of a tight staging block (texture_data.h): faces first, each with its levels.
std::vector<gpu::SubData> staged_levels(const gpu::TextureDesc& desc, const void* data) {
    std::vector<gpu::SubData> out;
    const auto* at = static_cast<const uint8_t*>(data);
    for (UINT face = 0; face < texture_faces(desc); ++face)
        for (UINT level = 0; level < texture_data_levels(desc); ++level) {
            const TextureLevel layout = texture_level(desc, level);
            out.push_back({at, layout.row_bytes, layout.row_bytes * layout.rows});
            at += layout.bytes();
        }
    return out;
}

gpu::TextureDesc depth_desc(uint32_t width, uint32_t height) {
    gpu::TextureDesc desc;
    desc.width = width;
    desc.height = height;
    desc.format = gpu::FORMAT_DEPTH;
    desc.target = true;
    return desc;
}

}  // namespace

Resources::Resources(jet2gxm::MemoryDevice& memory, const ShaderRefs& shaders, Log log, void* log_context)
    : shaders_(shaders),
      log_(log),
      log_context_(log_context),
      texture_arena_(memory, jet2gxm::texture_arena_spec()),
      geometry_arena_(memory, jet2gxm::geometry_arena_spec()),
      target_arena_(memory, jet2gxm::target_arena_spec()),
      texture_store_(texture_arena_),
      geometry_store_(geometry_arena_),
      target_pool_(target_arena_) {}

bool Resources::init(std::string& err) {
    if (!texture_arena_.init(err) || !geometry_arena_.init(err) || !target_arena_.init(err)) return false;
    if (dummy_depth(kDisplayWidth, kDisplayHeight, 0) == nullptr) {
        err = "gxm: cannot make the scratch depth buffer";
        return false;
    }
    return true;
}

void Resources::log(const std::string& line) const {
    if (log_ != nullptr) log_(log_context_, line.c_str());
}

bool Resources::create_texture(const gpu::Texture* handle, const gpu::TextureDesc& desc, const void* data) {
    TextureEntry& entry = textures_.insert(handle);
    entry.identity = next_identity_++;
    entry.width = desc.width;
    entry.height = desc.height;
    entry.format = desc.format;
    if (desc.target)
        create_target(entry, desc);
    else
        create_sampled(entry, desc, data);
    return entry.kind != TextureEntry::Kind::Failed;
}

void Resources::create_target(TextureEntry& entry, const gpu::TextureDesc& desc) {
    std::string err;
    jet2gxm::Target* target = target_pool_.create(desc, err);
    if (target == nullptr) {
        log("gxm: " + err);
        return;
    }
    entry.target = target;
    if (target->kind == jet2gxm::TargetKind::Depth) {
        if (calls::depth_surface_init(&entry.depth_surface, target->depth, target->memory.data))
            entry.kind = TextureEntry::Kind::Depth;
        return;
    }
    if (calls::colour_surface_init(&entry.colour_surface, target->colour, target->memory.data) &&
        calls::texture_init_target(&entry.words, target->colour, target->memory.data))
        entry.kind = TextureEntry::Kind::Colour;
    entry.facts = TextureShapeFacts{1, false, true, !is_power_of_two(desc.width) || !is_power_of_two(desc.height)};
}

void Resources::create_sampled(TextureEntry& entry, const gpu::TextureDesc& desc, const void* data) {
    std::string err;
    jet2gxm::StoredTexture* stored = texture_store_.create(desc, err);
    if (stored == nullptr) {
        log("gxm: " + err);
        return;
    }
    entry.stored = stored;
    const jet2gxm::TexturePlan& plan = stored->plan;
    if (!plan.note.empty()) log("gxm: " + plan.note);

    // Converted here, on the render thread: the draws that sample it follow in the ring.
    std::vector<gpu::SubData> levels;
    if (data != nullptr) levels = staged_levels(desc, data);
    const bool converted = jet2gxm::convert_image(plan, data != nullptr ? levels.data() : nullptr, stored->data(),
                                                  convert_scratch_, err);
    texture_store_.mark_converted(stored);
    if (!converted || !calls::texture_init(&entry.words, plan, stored->data())) {
        log("gxm: texture " + std::to_string(desc.width) + "x" + std::to_string(desc.height) + " " + err);
        return;
    }
    entry.facts = TextureShapeFacts{plan.levels, plan.faces == 6, plan.shape == jet2gxm::TextureShape::Linear,
                                    !is_power_of_two(plan.width) || !is_power_of_two(plan.height)};
    entry.kind = TextureEntry::Kind::Sampled;
}

void Resources::release_texture(const gpu::Texture* handle) {
    const std::unique_ptr<TextureEntry> entry = textures_.take(handle);
    if (entry == nullptr) return;
    if (entry->stored != nullptr) texture_store_.release(entry->stored);
    if (entry->target != nullptr) target_pool_.release(entry->target);
}

bool Resources::create_geometry(const gpu::Geometry* handle, const float* vertices, uint32_t stride,
                                uint32_t vertex_count, const uint32_t* indices, uint32_t index_count) {
    std::string err;
    GeometryEntry& entry = geometry_.insert(handle);
    entry.kept = geometry_store_.create(vertices, stride, vertex_count, indices, index_count, err);
    if (entry.kept == nullptr) log("gxm: " + err);
    return entry.kept != nullptr;
}

void Resources::release_geometry(const gpu::Geometry* handle) {
    const std::unique_ptr<GeometryEntry> entry = geometry_.take(handle);
    if (entry != nullptr && entry->kept != nullptr) geometry_store_.release(entry->kept);
}

void Resources::create_shader(const gpu::Shader* handle) {
    ShaderEntry& entry = shader_entries_.insert(handle);
    const ShaderRef* ref = shaders_.ref_of(handle);
    entry.resolved = ref != nullptr;
    if (entry.resolved) entry.ref = *ref;
}

void Resources::release_shader(const gpu::Shader* handle) { shader_entries_.take(handle); }

void Resources::note_use(TextureEntry& entry, uint32_t serial) {
    if (entry.stored != nullptr) texture_store_.note_use(*entry.stored, serial);
    if (entry.target != nullptr) target_pool_.note_use(*entry.target, serial);
}

void Resources::retire(uint32_t completed_serial) {
    texture_store_.retire(completed_serial);
    geometry_store_.retire(completed_serial);
    target_pool_.retire(completed_serial);
}

bool Resources::waiting_can_help() const {
    return texture_arena_.waiting_can_help() || geometry_arena_.waiting_can_help() || target_arena_.waiting_can_help();
}

DepthSurface* Resources::dummy_depth(uint32_t width, uint32_t height, uint32_t serial) {
    if (dummy_target_ == nullptr || dummy_target_->width < width || dummy_target_->height < height) {
        std::string err;
        const uint32_t new_width = width > kDisplayWidth ? width : kDisplayWidth;
        const uint32_t new_height = height > kDisplayHeight ? height : kDisplayHeight;
        jet2gxm::Target* target = target_pool_.create(depth_desc(new_width, new_height), err);
        if (target == nullptr ||
            !calls::depth_surface_init(&dummy_surface_, target->depth, target->memory.data)) {
            log("gxm: scratch depth buffer: " + err);
            return nullptr;
        }
        if (dummy_target_ != nullptr) target_pool_.release(dummy_target_);
        dummy_target_ = target;
    }
    target_pool_.note_use(*dummy_target_, serial);
    return &dummy_surface_;
}

}  // namespace jet2::gxm
