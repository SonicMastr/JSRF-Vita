#pragma once
// The Direct3D recorder's back (spec M18-D4.1): it runs the front's packets and makes, in today's order, every
// rhi::FrameList call today's recording code made. It owns the frame being recorded, the device state production reads
// (BackState) and its own scratch; it reads nothing else: no guest memory, no shadow, no kernel (its include fence).
//
// The front decides; the back produces. Each run(...) below is one packet's production. In `inline` mode the front
// calls them inside its own call, with direct views; from the ring (deferred and thread modes) execute() dispatches a
// packet by its type and destroys its body.
#include <rhi/rhi.h>

#include <cstddef>
#include <cstdint>

#include "xd3d8_back/back_log.h"
#include "xd3d8_back/back_state.h"
#include "xd3d8_back/packet_ring.h"
#include "xd3d8_back/packets.h"

namespace xd3d8::detail {

// The back's one door to the FrameQueue and to the frame digest log (spec M18-D4.6, D10): plain function pointers, set
// by the front, so the back includes nothing of the host.
struct FrameSink {
    rhi::FrameList (*acquire)(void* ctx) = nullptr;             // a recording to fill: cleared storage, or a new one
    void (*finished)(void* ctx, const rhi::FrameList& frame) = nullptr;   // a frame is done, before it is handed over
    void (*push)(void* ctx, rhi::FrameList&& frame) = nullptr;  // hands a finished frame to the render thread
    void* ctx = nullptr;
};

class BackRecorder {
public:
    BackRecorder(const FrameSink& sink, const BackLog& log) : sink_(sink), log_(log) {}
    BackRecorder(const BackRecorder&) = delete;
    BackRecorder& operator=(const BackRecorder&) = delete;

    const BackLog& log() const { return log_; }
    BackState& state() { return state_; }
    const BackState& state() const { return state_; }

    // ---- The frame ----
    // Acquires a recording, empties it, reserves room for about the last frame's draws and begins frame
    // `frame_number` (today's open_frame before its first pass).
    void run(OpenFramePacket& p);
    void run(BeginPassPacket& p);
    void run(EndPassPacket& p);
    void run(ClearPacket& p);
    // Ends the pass, presents, notes the frame's sizes for the next reservation, then hands the frame to the digest log
    // and the queue.
    void run(PresentPacket& p);

    // ---- Textures ----
    void run(TextureCreatePacket& p);
    void run(TextureUploadPacket& p);   // the level's buffer moves into the frame
    void run(TextureDestroyPacket& p);

    // ---- The device state production reads ----
    void run(TransformPacket& p);
    void run(MaterialPacket& p);
    void run(LightPacket& p);
    void run(LightEnablePacket& p);
    void run(ViewportPacket& p);
    void run(VertexConstantsPacket& p);
    void run(DeviceParamsPacket& p);

    // Executes the packet `header` names, from the ring, and destroys its body; the caller releases it.
    void execute(const PacketHeader& header);

    // The frame being recorded (between an OpenFrame and its Present), for the draws the front still produces in one
    // piece and for the tests, which read and write it directly in `inline` mode.
    rhi::FrameList& recording() { return recording_; }
    bool recording_open() const { return open_; }
    // Today's finish_frame: ends the pass, presents and gives the frame back instead of handing it over (tests).
    rhi::FrameList finish();

private:
    FrameSink sink_;
    BackLog log_;
    BackState state_;
    rhi::FrameList recording_;          // the frame between OpenFrame and Present
    bool open_ = false;
    // The previous frame's recurring draw bytes and draw count (not its one-time texture uploads), for the next
    // frame's reservation (M15 device memory note).
    size_t last_frame_draw_bytes_ = 0;
    size_t last_frame_draws_ = 0;
};

}  // namespace xd3d8::detail
