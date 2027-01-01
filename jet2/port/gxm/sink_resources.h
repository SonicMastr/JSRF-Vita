// What the render thread keeps for the device's textures, in gpu::Texture::render (objects.h): the libgxm words and
// surfaces over the memory the device allocated, and the scene planner's view of a render target. Shaders and kept
// geometry need nothing of their own: a draw reads gpu::Shader::ref and gpu::Geometry::kept.
//
// And the one piece of target memory that is this thread's own: a depth buffer for the scenes that have none.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "gpu.h"
#include "gxm_calls.h"
#include "memory.h"
#include "objects.h"
#include "scenes.h"
#include "state.h"

namespace jet2::gxm {

struct TextureEntry {
    enum class Kind : uint8_t { Sampled, Colour, Depth, Failed };
    Kind kind = Kind::Failed;
    uint32_t identity = 0;   // unique, for the binding shadow; a handle's address is reused
    uint32_t width = 0, height = 0;
    gpu::Format format = gpu::FORMAT_BGRA8;
    TextureShapeFacts facts;
    TextureWords words{};                      // of a sampled texture or a colour target
    const gpu::Texture* texture = nullptr;     // the device's object
    bool converted = false;                    // a sampled texture's memory has been seen written
    ColourSurface colour_surface{};
    DepthSurface depth_surface{};
    // The same memory laid out for a 2x scene (msaa.h), when the target was made large enough for one.
    DepthSurface msaa_depth_surface{};
    bool has_msaa_depth = false;
    SurfaceState surface;                      // the scene planner's view of a target
    size_t slot = 0;                           // in TextureRecords
};

using LogFunction = void (*)(void* context, const char* line);

class TextureRecords {
public:
    TextureRecords(LogFunction log, void* log_context) : log_(log), log_context_(log_context) {}

    // Makes the entry of a texture whose storage the device has allocated, and sets texture.render. What libgxm
    // refuses is kept as Kind::Failed, so that its draws are counted and not mistaken for draws without it.
    TextureEntry& create(gpu::Texture& texture);
    // Frees the entry and clears texture.render; the object is not looked at again (objects.h).
    void release(gpu::Texture& texture);
    static TextureEntry* of(const gpu::Texture* texture) {
        return texture == nullptr ? nullptr : static_cast<TextureEntry*>(texture->render);
    }
    size_t live() const { return entries_.size(); }

private:
    void describe_target(TextureEntry& entry, const jet2gxm::Target& target);
    void describe_sampled(TextureEntry& entry, jet2gxm::StoredTexture& stored);
    void log(const std::string& line) const;

    LogFunction log_;
    void* log_context_;
    std::vector<std::unique_ptr<TextureEntry>> entries_;
    uint32_t next_identity_ = 16;   // below are the sink's own textures
};

// A depth buffer for a scene without one: never loaded or stored, but the guide asks for memory so that a partial
// render can keep depth (Graphics Internals Guide 3.5).
class SpareDepth {
public:
    explicit SpareDepth(jet2gxm::MemoryDevice& memory) : memory_(memory) {}
    ~SpareDepth();
    SpareDepth(const SpareDepth&) = delete;
    SpareDepth& operator=(const SpareDepth&) = delete;

    // At least width x height, and at least the screen. One that is too small in either direction is replaced by one that
    // is no smaller than it in both, and stays until the end (a scene may still use it).
    // Null and `err` when there is no memory.
    DepthSurface* get(uint32_t width, uint32_t height, std::string& err);

private:
    jet2gxm::MemoryDevice& memory_;
    std::vector<jet2gxm::MemoryBlock> blocks_;
    uint32_t width_ = 0, height_ = 0;
    DepthSurface surface_{};
};

}  // namespace jet2::gxm
