#pragma once
// The front's side of the Direct3D recorder (spec M18-D4.1, D4.2, D4.5): every entry runs its front part and hands its
// back part over as a packet through here. In `inline` mode, today's behaviour and the default, a packet is built on
// the stack and the back runs it at once, inside the call, reading direct views of the live bytes.
#include <xd3d8_back/back_recorder.h>
#include <xd3d8_back/packets.h>

#include <memory>
#include <utility>
#include <vector>

#include "texture_cache.h"

namespace xd3d8::detail {

class Recorder : public TextureSink {
public:
    explicit Recorder(BackRecorder& back) : back_(back) {}
    Recorder(const Recorder&) = delete;
    Recorder& operator=(const Recorder&) = delete;

    // Hands one packet to the back.
    template <typename P>
    void send(P packet) {
        back_.run(packet);
    }

    // TextureSink: the texture bookkeeping's commands, as texture packets (spec M18-D4.2).
    void create(rhi::TextureId id, const rhi::TextureDesc& desc) override;
    void upload(rhi::TextureId id, uint32_t mip, std::shared_ptr<const std::vector<uint8_t>> pixels) override;
    void destroy(rhi::TextureId id) override;

private:
    BackRecorder& back_;
};

}  // namespace xd3d8::detail
