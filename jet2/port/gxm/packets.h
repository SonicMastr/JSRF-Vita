// The hand-off from the device layer's thread to the encode thread (M33a, JET2_GXM_ENCODE=thread): each of the
// device's calls (backend.h Calls) as a packet in a ring of its own (ring.h), in the order of the calls. PacketWriter
// writes them on the device layer's thread; PacketPlayer turns them back into calls of a Backend on the encode thread.
//
// A draw's packet holds its shaders, geometry, textures and counts, and of the rest only what changed since the packet
// before. The player keeps a gpu::Draw and applies the changes to it, so the Backend sees each draw as the game gave it.
// What changed is told, not found by comparing, where device.cpp can tell it (device/device_patches.py):
//   - the view, the fixed state and each stage's sampler carry a generation in gpu::Draw, bumped where Prepare makes
//     them again (0: unknown, send it);
//   - the vertex programs' constants are one block of device.cpp's, whose written rows it marks as it writes them
//     (jet2_gxm_constant_rows below). The player keeps a copy of the block and takes the marked rows;
//   - every other constant block (the fixed pipeline's, the pixel constants, a screen effect's own) is sent whole when
//     its generation is not the one sent last.
// The vertices and indices of a draw that brings them (about 50 a frame, a few KB each) are gone after the call, so the
// writer copies them: into the packet, which the encode thread copies on into the frame slot, or into a block of the
// staging heap when they are large. Both keep the frame slots' allocator the encode thread's alone, with no lock and no
// second block of GPU memory; the second copy is the encode thread's.
//
// JET2_GXM_ENCODE=check also sends every draw whole, and the player counts and names what differs from the changes.
#pragma once

#include <atomic>
#include <cstdint>
#include <vector>

#include "backend.h"
#include "ring.h"

extern "C" {
// device.cpp's (gxm/device_patches.py): the block the vertex programs' constants are made in, of `bytes` bytes, whose
// rows of 16 bytes it marks as it writes them. `compared`: the rows it writes for every draw with values that seldom
// change (the depth reverse, the reserved viewport constants), which the writer compares instead. All on the thread
// that draws. Without the GXM device's writer the marks are only bits.
void jet2_gxm_constant_block(const void* block, unsigned bytes, const unsigned* compared, unsigned count);
void jet2_gxm_constant_rows(unsigned first, unsigned count);
}

namespace jet2::gxm {

constexpr uint32_t kPacketRingBytes = 1u << 20;      // about two frames of packets
constexpr uint32_t kInlineStreamBytes = 16u << 10;   // of a draw's vertices and indices, else a staging block

class PacketWriter final : public Calls {
public:
    // `check`: every draw also goes whole, for the player to compare (JET2_GXM_ENCODE=check).
    // It forgets the block told before (one writer a device): a block is told after the device exists.
    PacketWriter(Ring& ring, Staging& staging, bool check);

    void draw(const gpu::Draw& d) override;
    void texture(gpu::Texture* texture, const gpu::TextureDesc& desc, void* staged) override;
    void geometry(gpu::Geometry* geometry, void* staged, UINT stride, UINT vertex_count, UINT index_count) override;
    void shader(gpu::Shader* shader, gpu::Stage stage, uint16_t attributes) override;
    void release(gpu::Texture* texture) override;
    void release(gpu::Geometry* geometry) override;
    void texture_scanned(gpu::Texture* texture, const TextureFacts& facts) override;
    void scanned(ScanResult* result) override;
    void clear_colour(gpu::Texture* target, const float rgba[4], const RECT* rects, UINT count) override;
    void clear_depth(gpu::Texture* target, bool depth, bool stencil, float z, uint8_t s) override;
    void copy(gpu::Texture* to, gpu::Texture* from) override;
    bool read(gpu::Texture* texture, std::vector<uint8_t>& pixels, UINT& width, UINT& height) override;
    void end_frame(gpu::Texture* back, UINT width, UINT height, uint32_t cells_meshes, uint32_t cells_bytes) override;
    void present() override;
    void set_vsync(bool on) override;
    void flush() override;
    void settle() override;
    void drain() override;
    void shutdown() override;

    uint64_t draw_packet_bytes() const { return draw_packet_bytes_; }
    uint64_t dropped_draws() const { return dropped_draws_; }   // no staging memory for large streams

private:
    static constexpr uint32_t kShadowRows = 4;   // of the compared rows

    // Marks what of the block the player lacks; returns the dirty rows as runs in runs_.
    uint32_t block_runs(const uint8_t* block);

    Ring& ring_;
    Staging& staging_;
    const bool check_;
    uint64_t draw_packet_bytes_ = 0, dropped_draws_ = 0;

    // What the player's draw holds. 0: a generation of unknown content, so the next is sent.
    bool targets_sent_ = false;
    const gpu::Texture* colour_ = nullptr;
    const gpu::Texture* depth_ = nullptr;
    uint32_t view_generation_ = 0, state_generation_ = 0, sampler_generation_[4] = {};
    bool block_sent_ = false;   // the player has the whole constant block
    uint8_t shadow_[kShadowRows][16] = {};
    uint32_t other_generation_ = 0, other_bytes_ = 0;
    const void* other_at_ = nullptr;
    const void* pixel_at_ = nullptr;
    uint32_t pixel_generation_ = 0, pixel_bytes_ = 0;

    struct Run {
        uint16_t first, count;
    };
    std::vector<Run> runs_;
};

class PacketPlayer {
public:
    // `log`: the check's differences (may be null).
    PacketPlayer(Calls& backend, Staging& staging, void (*log)(const char* line))
        : backend_(backend), staging_(staging), log_(log) {}

    void play(const RecordHeader& packet);
    // The encode thread's loop: plays the ring until `stop` is set, the ring then empty (Ring::wake_consumer).
    void run(Ring& ring, const std::atomic<bool>& stop);
    // Differences the check found so far (any thread).
    uint32_t differing() const { return differing_.load(std::memory_order_relaxed); }

private:
    void draw(const uint8_t* at);
    void compare(const uint8_t* at);

    Calls& backend_;
    Staging& staging_;
    void (*log_)(const char* line);
    gpu::Draw draw_{};
    // The player numbers the parts of draw_ itself, a new number for each it takes from a packet: the generations the
    // Backend reads (encode.h DrawInfo).
    uint32_t part_generation_ = 0;
    std::vector<uint8_t> block_, other_, pixel_;   // the constants as the player holds them
    std::atomic<uint32_t> differing_{0};
};

}  // namespace jet2::gxm
