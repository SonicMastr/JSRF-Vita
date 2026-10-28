#pragma once
// Spec M24-D0: the change census, a diagnostic (--d3d-change-census <first>-<last>, off by default). For the presented
// frames in its window it counts, per draw, which groups of the draw's inputs differ from the previous draw's, and the
// packets the front sends by type and bytes. The table decides the order of M24's steps (a repeat draw, D2, is a draw
// with no changed group). It changes no output: it reads the shadows and the device and only counts.
#include <xd3d8_back/packets.h>
#include <xd3d8_back/render_state_ids.h>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace xd3d8::detail {

// The groups of a draw's inputs. The snapshot's guarded bytes (0x0019DEE0-0x0019E327) are split by the stage blocks
// (D3D_g_DeferredTextureState, 0x80 bytes a stage) and the render states: 0-56 are the register-combiner configuration
// (AGENTS.md shader rules: read from D3D_g_RenderState[0..56]), 57-145 everything else. The rest are host inputs the
// front's decisions read: SetVertexShader's argument, stream 0's buffer and stride, the four bound textures, the open
// pass's colour target and SetPixelShader's argument.
enum ChangeGroup : uint32_t {
    kGroupStage0,
    kGroupStage1,
    kGroupStage2,
    kGroupStage3,
    kGroupCombinerStates,
    kGroupOtherStates,
    kGroupVertexShader,
    kGroupStream,
    kGroupTexture0,
    kGroupTexture1,
    kGroupTexture2,
    kGroupTexture3,
    kGroupTarget,
    kGroupPixelShader,
    kChangeGroups,
};
// The name the census line uses for each group.
const char* change_group_name(uint32_t group);

// What one draw read, captured only while the census is on.
struct DrawInputs {
    uint8_t snapshot[kSnapshotBytes] = {};
    uint32_t vertex_shader = 0;
    uint64_t stream_buffer = 0;   // a host pointer's value: only compared
    uint32_t stream_stride = 0;
    std::array<uint64_t, 4> textures{};
    uint32_t target = 0;
    uint32_t pixel_shader = 0;
};

// The groups (one bit each, ChangeGroup order) in which `a` and `b` differ.
uint32_t changed_groups(const DrawInputs& a, const DrawInputs& b);

class ChangeCensus {
public:
    // The census counts the draws and packets of frames first..last (presented frame numbers, inclusive). Off until set.
    void set_window(uint64_t first, uint64_t last);
    bool active() const { return active_; }

    // The census keeps the number of the frame being recorded itself: 1 until the first Present, then one more than the
    // last presented frame (Swap's count, present.cpp). It needs no device, so packets sent while CreateDevice runs count.
    uint64_t frame() const { return frame_; }

    // A draw call reached the front (draws, End). Its inputs are compared with the previous draw's, counted inside the
    // window or skipped outside it.
    void on_draw(const DrawInputs& inputs);
    // The front sent a packet of `type` and `bytes` (Recorder::send).
    void on_packet(PacketType type, size_t bytes);
    // Frame `presented` was presented. After the window's last frame the census returns its lines, once; empty otherwise.
    std::vector<std::string> on_present(uint64_t presented);

    // The counts so far, for the tests.
    uint64_t draws() const { return draws_; }
    uint64_t repeat_draws() const { return repeat_draws_; }
    uint64_t group_changes(uint32_t group) const { return group_changes_[group]; }
    uint64_t packets(PacketType type) const { return packets_[size_t(type)]; }
    uint64_t packet_bytes(PacketType type) const { return packet_bytes_[size_t(type)]; }

private:
    bool in_window() const { return frame_ >= first_ && frame_ <= last_; }

    bool active_ = false;
    bool reported_ = false;
    uint64_t frame_ = 1;
    uint64_t first_ = 0;
    uint64_t last_ = 0;
    bool have_previous_ = false;
    DrawInputs previous_;
    uint64_t draws_ = 0;
    uint64_t repeat_draws_ = 0;   // draws with no changed group
    std::array<uint64_t, kChangeGroups> group_changes_{};
    // How many groups changed at once: [0] none (a repeat), [1] one, [2] two, [3] three or more.
    std::array<uint64_t, 4> changed_at_once_{};
    std::array<uint64_t, size_t(PacketType::kCount)> packets_{};
    std::array<uint64_t, size_t(PacketType::kCount)> packet_bytes_{};
};

// The front's census (one, as there is one device).
ChangeCensus& change_census();
// Whether the census is on: set by set_change_census before the guest runs, read by Recorder::send on the front's thread
// (a plain bool: one writer, before any reader exists).
extern bool g_change_census_on;

}  // namespace xd3d8::detail
