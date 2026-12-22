// What the render thread keeps for the producer's handles: textures (sampled, colour targets, depth buffers), kept
// geometry and shaders, and the arenas they live in. Creation converts and copies at once; release frees after the
// last frame that used the memory has finished (the stores' deferred free, fed by retire()).
#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include "geometry.h"
#include "gpu.h"
#include "gxm_calls.h"
#include "memory.h"
#include "pointer_map.h"
#include "programs.h"
#include "scenes.h"
#include "state.h"
#include "targets.h"
#include "textures.h"

namespace jet2::gxm {

// Adapter: what the device resolved for a shader handle on the game thread (programs.h resolve_shader). The records
// carry only the handle, and only the device knows its own gpu::Shader (see the report, "Needed from records/Sink").
class ShaderRefs {
public:
    virtual ~ShaderRefs() = default;
    virtual const ShaderRef* ref_of(const gpu::Shader* shader) const = 0;
};

struct TextureEntry {
    enum class Kind : uint8_t { Sampled, Colour, Depth, Failed };
    Kind kind = Kind::Failed;
    uint32_t identity = 0;   // unique, for the binding shadow; a handle's address is reused
    uint32_t width = 0, height = 0;
    gpu::Format format = gpu::FORMAT_BGRA8;
    TextureShapeFacts facts;
    TextureWords words{};    // of a sampled texture or a colour target
    jet2gxm::StoredTexture* stored = nullptr;   // Sampled
    jet2gxm::Target* target = nullptr;          // Colour and Depth
    ColourSurface colour_surface{};
    DepthSurface depth_surface{};
    SurfaceState surface;                       // the scene planner's view of a target
};

struct GeometryEntry {
    jet2gxm::KeptGeometry* kept = nullptr;   // null: it could not be kept
};

// A copy, so that the draws do not depend on how long the device keeps its own.
struct ShaderEntry {
    bool resolved = false;
    ShaderRef ref;
};

class Resources {
public:
    using Log = void (*)(void* context, const char* line);

    Resources(jet2gxm::MemoryDevice& memory, const ShaderRefs& shaders, Log log, void* log_context);
    bool init(std::string& err);

    // data: the tight staging block of records.h, or null (the caller releases it). A texture that cannot be made is
    // kept as Kind::Failed, so that its draws are counted and not mistaken for draws without it; returns false.
    bool create_texture(const gpu::Texture* handle, const gpu::TextureDesc& desc, const void* data);
    void release_texture(const gpu::Texture* handle);
    bool create_geometry(const gpu::Geometry* handle, const float* vertices, uint32_t stride, uint32_t vertex_count,
                         const uint32_t* indices, uint32_t index_count);
    void release_geometry(const gpu::Geometry* handle);
    void create_shader(const gpu::Shader* handle);
    void release_shader(const gpu::Shader* handle);

    TextureEntry* texture(const gpu::Texture* handle) const {
        return handle == nullptr ? nullptr : textures_.find(handle);
    }
    const GeometryEntry* geometry(const gpu::Geometry* handle) const { return geometry_.find(handle); }
    const ShaderRef* shader(const gpu::Shader* handle) const {
        const ShaderEntry* entry = handle == nullptr ? nullptr : shader_entries_.find(handle);
        return entry != nullptr && entry->resolved ? &entry->ref : nullptr;
    }

    void note_use(TextureEntry& entry, uint32_t serial);
    void note_use(jet2gxm::KeptGeometry& geometry, uint32_t serial) { geometry_store_.note_use(geometry, serial); }
    // Frees what was released and is no longer read by any frame up to `completed_serial`.
    void retire(uint32_t completed_serial);
    // Released memory is waiting for a frame to finish, so waiting for the GPU may make room.
    bool waiting_can_help() const;

    // A depth buffer of at least width x height for a scene without one: never loaded or stored, but the guide asks for
    // memory so that a partial render can keep depth (3.5). Null when the pool is full.
    DepthSurface* dummy_depth(uint32_t width, uint32_t height, uint32_t serial);

    size_t live_textures() const { return texture_store_.live_count() + target_pool_.live_count(); }
    size_t live_geometry() const { return geometry_store_.live_count(); }

private:
    void create_target(TextureEntry& entry, const gpu::TextureDesc& desc);
    void create_sampled(TextureEntry& entry, const gpu::TextureDesc& desc, const void* data);
    void log(const std::string& line) const;

    const ShaderRefs& shaders_;
    Log log_;
    void* log_context_;
    jet2gxm::GpuArena texture_arena_, geometry_arena_, target_arena_;
    jet2gxm::TextureStore texture_store_;
    jet2gxm::GeometryStore geometry_store_;
    jet2gxm::TargetPool target_pool_;
    jet2gxm::ConvertScratch convert_scratch_;
    PointerMap<TextureEntry> textures_;
    PointerMap<GeometryEntry> geometry_;
    PointerMap<ShaderEntry> shader_entries_;
    uint32_t next_identity_ = 16;   // below are the sink's own textures

    jet2gxm::Target* dummy_target_ = nullptr;
    DepthSurface dummy_surface_{};
};

}  // namespace jet2::gxm
