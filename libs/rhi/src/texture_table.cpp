#include "texture_table.h"

#include <utility>

namespace rhi::detail {
namespace {

std::string texture_name(TextureId id) {
    return "texture " + std::to_string(id);
}

}  // namespace

std::string apply_texture_commands(const FrameList& frame, TextureTable& table) {
    TextureTable next = table;   // committed only when the whole frame is consistent
    size_t creates = 0, updates = 0, destroys = 0, draws = 0;
    for (const Command c : frame.commands()) {
        switch (c) {
            case Command::CreateTexture: {
                const TextureCreate& create = frame.texture_creates()[creates++];
                if (next.alive.count(create.id) != 0)
                    return "CreateTexture of " + texture_name(create.id) + ", which already exists";
                if (next.destroyed.count(create.id) != 0)
                    return "CreateTexture of " + texture_name(create.id) + ", which was destroyed (ids are never reused)";
                next.alive.emplace(create.id, create.desc);
                break;
            }
            case Command::UpdateTexture: {
                const TextureUpdate& update = frame.texture_updates()[updates++];
                const auto it = next.alive.find(update.id);
                if (it == next.alive.end())
                    return "UpdateTexture of " + texture_name(update.id) + ", which does not exist";
                if (update.mip >= it->second.mip_levels)
                    return "UpdateTexture of " + texture_name(update.id) + ": no mip level " + std::to_string(update.mip);
                const uint32_t expected = texture_level_size(it->second, update.mip);
                if (update.data.size != expected) {
                    return "UpdateTexture of " + texture_name(update.id) + " mip " + std::to_string(update.mip) + ": " +
                           std::to_string(update.data.size) + " bytes, expected " + std::to_string(expected);
                }
                break;
            }
            case Command::DestroyTexture: {
                const TextureId id = frame.texture_destroys()[destroys++];
                if (next.alive.erase(id) == 0) return "DestroyTexture of " + texture_name(id) + ", which does not exist";
                next.destroyed.insert(id);
                break;
            }
            case Command::Draw: {
                const DrawCall& draw = frame.draws()[draws++];
                for (const TextureBinding& binding : draw.textures) {
                    if (binding.texture != 0 && next.alive.count(binding.texture) == 0)
                        return "Draw binds " + texture_name(binding.texture) + ", which does not exist";
                }
                break;
            }
            default:
                break;   // the other commands name no texture
        }
    }
    table = std::move(next);
    return {};
}

}  // namespace rhi::detail
