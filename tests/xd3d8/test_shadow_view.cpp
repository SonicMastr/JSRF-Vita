// The back's view of a draw's snapshot (spec M18-D4.1, D4.2; plan Task T2.2): it reads the words the front reads from
// the live shadows, and only those inside the 1,096 snapshot bytes.
#include <doctest/doctest.h>

#include <xd3d8_back/shadow_view.h>

#include <vector>

#include "d3d_fixture.h"
#include "draw_state.h"
#include "render_states.h"

using namespace xd3d8;

TEST_CASE("M18-D4.2: a ShadowView reads the words render_state and stage_state read from the live shadows") {
    D3dFixture f;
    for (uint32_t state = 0; state <= detail::kRsLast; ++state) f.set_render_state(state, 0x1000u + state * 7u);
    for (uint32_t stage = 0; stage < 4; ++stage)
        for (uint32_t t = 0; t < 32; ++t) f.set_stage_state(stage, t, 0xA0000000u + stage * 0x100u + t);
    const detail::ShadowView view = detail::live_shadows();
    for (uint32_t state = 0; state <= detail::kRsLast; ++state) {
        CAPTURE(state);
        CHECK(view.render_state(state) == detail::render_state(state));
        CHECK(view.render_state(state) == 0x1000u + state * 7u);
    }
    for (uint32_t stage = 0; stage < 4; ++stage)
        for (uint32_t t = 0; t < 32; ++t) CHECK(view.stage_state(stage, t) == detail::stage_state(stage, t));

    // A copy of the bytes elsewhere reads the same: the back reads its own copy of a snapshot.
    const std::vector<uint8_t> copy(view.bytes(), view.bytes() + detail::kSnapshotBytes);
    const detail::ShadowView copied(copy.data());
    CHECK(copied.render_state(detail::kRsCullMode) == detail::render_state(detail::kRsCullMode));
    CHECK(copied.stage_state(3, 31) == detail::stage_state(3, 31));
}

TEST_CASE("M18-D4.2: the snapshot holds render states 0-145 and four stages of 32 states, and nothing past them") {
    CHECK(detail::ShadowView::render_state_in_snapshot(0));
    CHECK(detail::ShadowView::render_state_in_snapshot(145));
    CHECK_FALSE(detail::ShadowView::render_state_in_snapshot(146));
    CHECK(detail::ShadowView::stage_state_in_snapshot(3, 31));
    CHECK_FALSE(detail::ShadowView::stage_state_in_snapshot(4, 0));
    CHECK_FALSE(detail::ShadowView::stage_state_in_snapshot(0, 32));
    // The last render state's last byte is the snapshot's last byte.
    CHECK(detail::kRenderStateBase + (detail::kRsLast + 1) * 4 == detail::kSnapshotEnd);
}
