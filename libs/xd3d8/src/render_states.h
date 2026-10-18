#pragma once
// The front's reads of the live D3D state the game writes (spec M3a-D5): D3D_g_RenderState and
// D3D_g_DeferredTextureState through the shadows. The state numbers and value enums are xd3d8_back/render_state_ids.h
// (facts §5, §7), which the back shares; the back reads a draw's snapshot of these bytes instead (shadow_view.h).
#include <xd3d8_back/render_state_ids.h>

#include "shadows.h"

namespace xd3d8::detail {

// D3D_g_RenderState[state] (0x0019E0E0 + 4 * state), the slot the game reads back with GetRenderState.
inline DWORD render_state(DWORD state) { return shadows().read(kRenderStateBase + state * 4); }
// D3D_g_DeferredTextureState[stage * 32 + t] (0x0019DEE0 + stage * 0x80 + t * 4).
inline DWORD stage_state(DWORD stage, DWORD t) {
    return shadows().read(kTextureStateBase + stage * kTextureStageStride + t * 4);
}

}  // namespace xd3d8::detail
