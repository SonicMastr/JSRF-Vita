// M52: the shape of a particle's mesh as Progress's draw functions go through it (m52_count.h). A template over the
// game's structures, so the PC test can give it stand-ins (tests/profile).
#pragma once

#include <stdint.h>

#include "m52_count.h"

// Progress: meshes[matrixCount] each with entry, parts, partCount; drawMode, flags, secondMesh, partTextures. The
// skinned draw modes (3 to 5) draw secondMesh, the others every mesh of the tree that has an entry.
template <class Progress>
inline Jet2M52Shape jet2_m52_shape(const Progress & progress, bool animated) {
    Jet2M52Shape shape = {};
    shape.draw_mode = static_cast<uint32_t>(progress.drawMode);
    shape.flags = static_cast<uint32_t>(progress.flags);
    shape.animated = animated;
    const bool skinned = progress.drawMode >= 3 && progress.drawMode <= 5;
    const auto * mesh = skinned ? progress.secondMesh : progress.meshes;
    const uint32_t count = skinned ? 1 : progress.matrixCount;
    uint64_t first_key = 0, last_key = 0;
    for (uint32_t i = 0; mesh != nullptr && i < count; i++, mesh++) {
        if (!mesh->entry) continue;
        shape.nodes++;
        shape.vertices += mesh->entry->buffer->vertexCount;
        const bool strip = (mesh->entry->flags & 1) != 0;
        for (uint32_t j = 0; j < mesh->partCount; j++) {
            const auto & part = mesh->parts[j];
            shape.indices += strip ? part.triangles + 2 : part.triangles * 3;
            uint32_t texture = ~0u;
            if (progress.partTextures != nullptr && part.partTextureIndex < progress.partTextures[0]) {
                texture = progress.partTextures[part.partTextureIndex + 1];
            }
            const uint64_t key = uint64_t(texture) << 32 | static_cast<uint32_t>(part.texture);
            if (shape.parts == 0) first_key = key;
            else if (key != last_key) shape.changes++;
            last_key = key;
            shape.parts++;
        }
    }
    shape.wraps = shape.parts != 0 && last_key != first_key;
    return shape;
}
