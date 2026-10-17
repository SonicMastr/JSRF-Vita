#pragma once
// M17-D4a: what each pass of a frame needs from libgxm. Pure planning: no libgxm call is made here. The Vita
// execution core turns a PassPlan into sceGxmBeginScene arguments (force load/store, background depth and stencil on
// the depth-stencil surface) and into the clear draws it issues in command order.
//
// The rules, in short (the full text is spec M17-D4a):
//  - First use: the first pass that touches a colour or depth attachment clears what it would otherwise keep
//    (rhi::detail::first_use_clear, one written flag per colour and per depth surface).
//  - A leading clear of both depth and stencil (the pass begin, or Clear commands before the first draw) becomes the
//    surface's background and nothing is loaded. Colour has no background in libgxm: colour clears are geometry.
//  - Any other clear is a "clear draw" in command order.
//  - A pass with depth or stencil work that does not begin by clearing both planes needs the surface's history: it
//    force-loads when an earlier scene stored the surface. A scene stores when a later scene of the frame needs
//    history, and the last scene with depth work on each surface always stores, so the next frame can load it.
//  - A colour target without a depth texture draws on a scratch depth surface shared by all targets of its size. The
//    scratch has its own first-use flag but no history: it is never loaded and never stored, so nothing leaks from one
//    target to another (the GLES2 backend on vitaGL loses depth between passes the same way). Each scene starts at
//    background depth 1 and stencil 0, or at its leading clear.
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <rhi/rhi.h>

#include "gxm/m17/state_shadow.h"

namespace rhi::gxm::m17 {

// The Xbox frame (plan ruling R2): the ONE definition of the back buffer's size, used by the planner, the budget and the
// device. (The display's size is kDisplayTargetWidth/Height in present_plan.h.)
constexpr uint32_t kBackBufferWidth = 640;
constexpr uint32_t kBackBufferHeight = 480;

// The surface a pass draws on. The back buffer is {0, 0, 640, 480, false}. A target with a depth texture names both. A
// target without one has depth 0 and scratch = true: its depth is the scratch surface of its size.
struct SurfaceKey {
    TextureId color = 0;
    TextureId depth = 0;
    uint16_t w = uint16_t(kBackBufferWidth), h = uint16_t(kBackBufferHeight);
    bool scratch = false;
};
bool operator==(const SurfaceKey& a, const SurfaceKey& b);

// One clear that is geometry (M17-D4a): an oversized triangle in FILL mode with culling off, drawn in command order
// with the full-target viewport and region clip. Depth func ALWAYS with write = `depth` and z = `z`; stencil
// ALWAYS/REPLACE with ref `stencil_ref` and mask 0xFF when `stencil`; a no-blend fragment program writing all four
// channels when `color`, and the fragment program disabled when only depth or stencil is cleared.
struct ClearDraw {
    uint32_t before_draw = 0;        // index in frame.draws() of the first draw after this clear; the pass's end index if none
    int32_t clear_command = -1;      // index in frame.clears(); -1 = the pass begin's clear
    bool color = false, depth = false, stencil = false;   // the planes this draw writes
    uint8_t rgba[4] = {};            // to_byte(rgba): exact byte values, so the stored bytes equal what GLES2 stores
    float z = 1.0f;
    uint8_t stencil_ref = 0;
    rhi::Viewport viewport;          // the whole target: (0, 0, w, h, 0, 1)
    RegionClip region_clip;          // the whole target, inclusive: enabled, (0, 0, w - 1, h - 1)
};

struct PassPlan {
    size_t pass_index = 0;           // the pass's index in the frame (frame.pass_target(pass_index))
    uint32_t first_draw = 0;         // frame.draws()[first_draw, first_draw + draw_count) belong to the pass
    uint32_t draw_count = 0;
    SurfaceKey surface;
    bool depth_work = false;         // a draw tests or writes depth or stencil, or a clear touches either plane
    bool load_depth_stencil = false; // sceGxmDepthStencilSurfaceSetForceLoadMode
    bool store_depth_stencil = false;   // sceGxmDepthStencilSurfaceSetForceStoreMode
    std::optional<float> background_depth;      // set by a leading clear of both planes; none = the default, 1
    std::optional<uint8_t> background_stencil;  // likewise; none = the default, 0
    std::vector<ClearDraw> clear_draws;         // in command order, the pass begin's clear first
    bool color_first_use_black = false;         // the colour was undefined, so the pass clears it to opaque black
};

// What the planner remembers between passes and frames. Keep one for the life of the backend.
class SurfaceHistory {
public:
    // The size of a texture, from its CreateTexture. 0x0 when the id is unknown.
    void create_texture(TextureId id, uint32_t width, uint32_t height);
    // Forgets a destroyed texture's size and history (ids are never reused).
    void destroy_texture(TextureId id);
    bool known_texture(TextureId id) const { return sizes_.count(id) != 0; }
    void size_of(TextureId id, uint16_t& width, uint16_t& height) const;

    // Written flags for first_use_clear: colour by target id (0 = the back buffer), depth by depth surface.
    bool& color_written(TextureId color) { return color_written_[color]; }
    bool& depth_written(const SurfaceKey& surface);
    // Whether an earlier scene stored the depth surface (carried across frames). Never true for a scratch surface.
    bool depth_stored(const SurfaceKey& surface) const;
    void set_depth_stored(const SurfaceKey& surface);

private:
    static uint64_t depth_key(const SurfaceKey& surface);
    std::unordered_map<TextureId, std::pair<uint16_t, uint16_t>> sizes_;
    std::unordered_map<TextureId, bool> color_written_;
    std::unordered_map<uint64_t, bool> depth_written_;
    std::unordered_set<uint64_t> depth_stored_;
};

// The byte a colour channel stores: floor(clamp(x, 0, 1) * 255 + 0.5).
uint8_t to_byte(float value);

// One PassPlan per BeginPass of `frame`, in order. Updates `history`: texture sizes from the frame's Create and
// Destroy commands, the written flags, and which depth surfaces this frame stores.
std::vector<PassPlan> plan_passes(const FrameList& frame, SurfaceHistory& history);

// The raster fields of a clear draw as a BoundState (depth func ALWAYS and write, stencil, cull none, FILL, fragment
// enable, the full-target viewport and region clip), for the shadow and for the execution core.
BoundState clear_raster_state(const ClearDraw& clear);

}  // namespace rhi::gxm::m17
