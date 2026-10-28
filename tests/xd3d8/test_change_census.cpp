// Spec M24-D0: the change census. A draw's inputs are grouped (the four stage blocks, the combiner render states 0-56,
// the other render states, the vertex shader, stream 0, the four textures, the target, the pixel shader); a repeat draw
// changes none; only frames inside the window are counted, and the lines come once, after its last frame.
#include <doctest/doctest.h>

#include <string>
#include <vector>

#include "change_census.h"

using namespace xd3d8::detail;

namespace {

// The byte offset of render state `state` inside the snapshot (0x0019E0E0 + 4 * state, from 0x0019DEE0).
size_t render_state_offset(uint32_t state) {
    return size_t(kRenderStateBase - kSnapshotBegin) + 4 * state;
}

}  // namespace

TEST_CASE("M24-D0: changed_groups names the group of each changed input and nothing else") {
    const DrawInputs base;
    CHECK(changed_groups(base, base) == 0);
    for (uint32_t stage = 0; stage < 4; ++stage) {
        DrawInputs changed = base;
        changed.snapshot[stage * kTextureStageStride + 5] ^= 1;   // a byte inside stage `stage`'s block
        CHECK(changed_groups(base, changed) == (1u << (kGroupStage0 + stage)));
    }
    DrawInputs combiner = base;
    combiner.snapshot[render_state_offset(56) + 3] ^= 0x80;       // the last combiner state's top byte
    CHECK(changed_groups(base, combiner) == (1u << kGroupCombinerStates));
    DrawInputs other = base;
    other.snapshot[render_state_offset(57)] ^= 1;                 // ZFUNC, the first state after them
    CHECK(changed_groups(base, other) == (1u << kGroupOtherStates));
    DrawInputs last = base;
    last.snapshot[kSnapshotBytes - 1] ^= 1;                       // state 145's last byte
    CHECK(changed_groups(base, last) == (1u << kGroupOtherStates));

    DrawInputs host = base;
    host.vertex_shader = 0x152;
    host.stream_stride = 24;
    host.textures[2] = 0x1000;
    host.target = 7;
    host.pixel_shader = 3;
    CHECK(changed_groups(base, host) == ((1u << kGroupVertexShader) | (1u << kGroupStream) | (1u << kGroupTexture2) |
                                         (1u << kGroupTarget) | (1u << kGroupPixelShader)));
    DrawInputs buffer = base;
    buffer.stream_buffer = 0x2000;
    CHECK(changed_groups(base, buffer) == (1u << kGroupStream));
}

TEST_CASE("M24-D0: the census counts repeat draws, group changes and packets inside its window only") {
    ChangeCensus census;
    CHECK_FALSE(census.active());
    census.set_window(10, 11);
    CHECK(census.active());

    DrawInputs a;
    DrawInputs b = a;
    b.textures[0] = 0x1000;

    CHECK(census.frame() == 1);           // the first frame, before any Present
    CHECK(census.on_present(8).empty());  // frames 1-8 presented: frame 9 is being recorded
    CHECK(census.frame() == 9);
    census.on_draw(a);                    // before the window: sets the previous draw, counts nothing
    census.on_packet(PacketType::Draw, 200);
    CHECK(census.draws() == 0);
    CHECK(census.packets(PacketType::Draw) == 0);

    CHECK(census.on_present(9).empty());  // frame 10, inside the window
    census.on_draw(a);                    // the same inputs as the draw before it: a repeat draw
    census.on_draw(b);                    // texture 0 changed
    census.on_packet(PacketType::Draw, 200);
    CHECK(census.draws() == 2);
    CHECK(census.repeat_draws() == 1);
    CHECK(census.group_changes(kGroupTexture0) == 1);
    CHECK(census.group_changes(kGroupStage0) == 0);
    CHECK(census.packets(PacketType::Draw) == 1);
    CHECK(census.packet_bytes(PacketType::Draw) == 200);
    CHECK(census.packets(PacketType::Transform) == 0);

    CHECK(census.on_present(10).empty());     // the window is not over yet; frame 11 is being recorded
    census.on_draw(b);                        // a repeat again
    census.on_packet(PacketType::Transform, 72);
    CHECK(census.draws() == 3);
    CHECK(census.repeat_draws() == 2);
    CHECK(census.packets(PacketType::Transform) == 1);
    const std::vector<std::string> lines = census.on_present(11);
    REQUIRE_FALSE(lines.empty());
    CHECK(lines.front().find("d3d change census 10-11: 3 draws, 2 repeat") != std::string::npos);
    CHECK(census.on_present(12).empty());     // reported once

    census.on_draw(a);                        // after the window (frame 13): not counted
    CHECK(census.draws() == 3);
}
