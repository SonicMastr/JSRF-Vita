#include "texture_memory_vita.h"
#include <algorithm>
#include <cstring>

namespace rhi::gxm {
bool TextureMemory::descriptors(const FrameList& frame, const TexturePlan& plan,
                                std::vector<TextureDescriptors>& out, std::string& err) {
    out.clear();
    if (!memory_.data() && (!plan.writes.empty() || std::any_of(plan.passes.begin(), plan.passes.end(),
        [](const TexturePass& pass) { return pass.color.has_value() || pass.depth.has_value(); }) ||
        std::any_of(plan.draws.begin(), plan.draws.end(),
        [](const TextureDraw& draw) { return std::any_of(draw.begin(),draw.end(),[](const auto& image) { return image.has_value(); }); }))) {
        // One persistent CDRAM block, allocated only when textures first appear.
        // Target rendering writes this same backing that later textures sample.
        // SDK graphics 3.2 requires writable GPU mappings for surfaces.
        if (!memory_.allocate(kTexturePoolBytes, true, Mapping::Data, err)) return false;
    }
    out.resize(plan.draws.size());
    for (size_t index = 0; index < plan.draws.size(); ++index) {
      for (unsigned stage=0;stage<4;++stage) {
        if (!plan.draws[index][stage]) continue;
        const auto& image = *plan.draws[index][stage];
        const auto& sampler = frame.draws()[index].textures[stage].sampler;
        const bool manual = manual_linear_filter(image.desc, sampler);
        SceGxmTexture texture{};
        const auto address = [](AddressMode mode) {
            return mode == AddressMode::Wrap ? SCE_GXM_TEXTURE_ADDR_REPEAT : SCE_GXM_TEXTURE_ADDR_CLAMP;
        };
        const auto filter = [](Filter mode) {
            return mode == Filter::Point ? SCE_GXM_TEXTURE_FILTER_POINT : SCE_GXM_TEXTURE_FILTER_LINEAR;
        };
        if (!check(sceGxmTextureInitLinear(&texture, static_cast<uint8_t*>(memory_.data()) + image.offset,
                SCE_GXM_TEXTURE_FORMAT_A8B8G8R8, image.desc.width, image.desc.height, 1), "initialize sampled texture", err) ||
            !check(sceGxmTextureSetMinFilter(&texture, filter(manual ? Filter::Point : sampler.min)), "sampled min filter", err) ||
            !check(sceGxmTextureSetMagFilter(&texture, filter(manual ? Filter::Point : sampler.mag)), "sampled mag filter", err) ||
            !check(sceGxmTextureSetMipFilter(&texture, SCE_GXM_TEXTURE_MIP_FILTER_DISABLED), "disable sampled mips", err) ||
            !check(sceGxmTextureSetUAddrMode(&texture, address(sampler.u)), "sampled U address", err) ||
            !check(sceGxmTextureSetVAddrMode(&texture, address(sampler.v)), "sampled V address", err) ||
            !check(sceGxmTextureValidate(&texture), "validate sampled texture", err)) return false;
        out[index][stage] = texture;
      }
    }
    return true;
}

void TextureMemory::upload(const FrameList& frame, const TexturePlan& plan) {
    for (const auto& write : plan.writes) {
        auto* destination = static_cast<uint8_t*>(memory_.data()) + write.image.offset;
        if (!write.update) {
            std::memset(destination, 0, write.image.bytes);
            initialized_ += write.image.bytes;
            copies_ += write.copy_on_write ? 1 : 0;
            continue;
        }
        const auto& update = frame.texture_updates()[*write.update];
        const auto* source = frame.texture_bytes(update);
        const uint32_t source_row = write.image.desc.width * 4;
        // Copy directly into native storage; no temporary tightly-packed image
        // or per-draw upload. Padding was initialized when the revision began.
        if (source_row == write.image.row_bytes) std::memcpy(destination, source, update.data.size);
        else for (uint32_t y = 0; y < write.image.desc.height; ++y)
            std::memcpy(destination + size_t(y) * write.image.row_bytes, source + size_t(y) * source_row, source_row);
        uploaded_ += update.data.size;
    }
}
} // namespace rhi::gxm
