#include "texture_table.h"

#include <utility>

namespace rhi::detail {
namespace {

std::string texture_name(TextureId id) {
    return "texture " + std::to_string(id);
}

std::string size_text(const TextureDesc& desc) {
    return std::to_string(desc.width) + "x" + std::to_string(desc.height);
}

// Why `create` is not a valid texture (spec M8-D3), or "".
std::string create_problem(const TextureCreate& create) {
    const TextureDesc& d = create.desc;
    const std::string name = "CreateTexture of " + texture_name(create.id);
    switch (d.usage) {
        case TextureUsage::ColorTarget:
            if (d.format != TextureFormat::RGBA8 || d.mip_levels != 1) return name + ": a color target is RGBA8 with one level";
            break;
        case TextureUsage::DepthTarget:
            if (d.format != TextureFormat::D24S8 || d.mip_levels != 1) return name + ": a depth target is D24S8 with one level";
            break;
        case TextureUsage::Sampled:
            if (d.format == TextureFormat::D24S8) return name + ": D24S8 is only a depth target's format";
            break;
    }
    return "";
}

// Why a pass may not draw to `target` (spec M8-D3), or "".
std::string target_problem(const Target& target, const TextureTable& table) {
    if (target.color == 0) return "";   // the back buffer
    const auto color = table.alive.find(target.color);
    if (color == table.alive.end()) return "BeginPass draws to " + texture_name(target.color) + ", which does not exist";
    if (color->second.usage != TextureUsage::ColorTarget)
        return "BeginPass draws to " + texture_name(target.color) + ", which is not a color target";
    if (target.depth == 0) return "";
    const auto depth = table.alive.find(target.depth);
    if (depth == table.alive.end() || depth->second.usage != TextureUsage::DepthTarget)
        return "BeginPass uses " + texture_name(target.depth) + " as depth, which is not a depth target";
    if (depth->second.width != color->second.width || depth->second.height != color->second.height) {
        return "BeginPass: depth " + texture_name(target.depth) + " is " + size_text(depth->second) + ", color " +
               texture_name(target.color) + " is " + size_text(color->second);
    }
    return "";
}

}  // namespace

std::string apply_texture_commands(const FrameList& frame, TextureTable& table) {
    TextureTable next = table;   // committed only when the whole frame is consistent
    size_t creates = 0, updates = 0, destroys = 0, draws = 0, passes = 0;
    Target pass_target;   // the pass the commands are in
    for (const Command c : frame.commands()) {
        switch (c) {
            case Command::BeginPass: {
                pass_target = frame.pass_target(passes++);
                const std::string problem = target_problem(pass_target, next);
                if (!problem.empty()) return problem;
                break;
            }
            case Command::CreateTexture: {
                const TextureCreate& create = frame.texture_creates()[creates++];
                const std::string problem = create_problem(create);
                if (!problem.empty()) return problem;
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
                if (it->second.usage != TextureUsage::Sampled)
                    return "UpdateTexture of " + texture_name(update.id) + ", a render target";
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
                    if (binding.texture == 0) continue;
                    const auto it = next.alive.find(binding.texture);
                    if (it == next.alive.end())
                        return "Draw binds " + texture_name(binding.texture) + ", which does not exist";
                    if (it->second.usage == TextureUsage::DepthTarget)
                        return "Draw binds " + texture_name(binding.texture) + ", a depth target";
                    // The NV2A would read what it is writing; a GPU forbids it (a feedback loop).
                    if (binding.texture == pass_target.color)
                        return "Draw samples " + texture_name(binding.texture) + ", which its pass draws to";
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
