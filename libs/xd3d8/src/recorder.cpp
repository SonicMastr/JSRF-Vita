#include "recorder.h"

namespace xd3d8::detail {

void Recorder::create(rhi::TextureId id, const rhi::TextureDesc& desc) {
    TextureCreatePacket p;
    p.id = id;
    p.desc = desc;
    send(p);
}

void Recorder::upload(rhi::TextureId id, uint32_t mip, std::shared_ptr<const std::vector<uint8_t>> pixels) {
    TextureUploadPacket p;
    p.id = id;
    p.mip = mip;
    p.pixels = std::move(pixels);
    send(std::move(p));
}

void Recorder::destroy(rhi::TextureId id) {
    TextureDestroyPacket p;
    p.id = id;
    send(p);
}

}  // namespace xd3d8::detail
