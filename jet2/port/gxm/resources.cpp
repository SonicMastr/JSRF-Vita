#include "resources.h"

#include <cassert>
#include <cstring>
#include <string>

#include "objects.h"
#include "texture_data.h"

namespace jet2::gxm {

void InlineResourceWorker::convert_texture(gpu::Texture& texture, void* data, Staging& staging) {
    if (jet2gxm::StoredTexture* stored = texture.stored) {
        // The staging block is tight, faces first, each with its supplied levels (pack_texture_data): rebuild the
        // SubData array convert_image reads.
        const uint32_t levels = texture_data_levels(texture.desc);
        const uint32_t faces = texture_faces(texture.desc);
        levels_.clear();
        const auto* at = static_cast<const uint8_t*>(data);
        for (uint32_t face = 0; data && face < faces; face++) {
            for (uint32_t level = 0; level < levels; level++) {
                const TextureLevel layout = texture_level(texture.desc, level);
                levels_.push_back(gpu::SubData{at, layout.row_bytes, layout.row_bytes * layout.rows});
                at += layout.bytes();
            }
        }
        std::string error;
        const bool converted = jet2gxm::convert_image(stored->plan, data ? levels_.data() : nullptr, stored->data(),
                                                      scratch_, error);
        // It only fails for a missing level, which a packed block cannot have.
        assert(converted);
        (void)converted;
        stored->converted.store(true, std::memory_order_release);
    }
    if (data) staging.release(data);
}

void InlineResourceWorker::write_geometry(gpu::Geometry& geometry, void* block, Staging& staging) {
    const jet2gxm::GeometryPlan& plan = geometry.kept->plan;
    const auto* bytes = static_cast<const uint8_t*>(block);
    std::string error;
    if (!jet2gxm::write_geometry(plan, reinterpret_cast<const float*>(bytes),
                                 reinterpret_cast<const uint32_t*>(bytes + plan.vertex_bytes),
                                 geometry.kept->memory.data, error))
        geometry.broken.store(true, std::memory_order_relaxed);
    geometry.ready.store(true, std::memory_order_release);
    staging.release(block);
}

}  // namespace jet2::gxm
