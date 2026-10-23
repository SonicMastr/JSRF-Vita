#include "game_overrides.h"

// The core's functions the override lists name (their headers are private to the core, game/src), as the hybrid
// host's area tables include them (game/hybrid/src/rows/).
#include "collision/collision.h"
#include "common/dword_setters.h"
#include "common/list_at_0c.h"
#include "common/read_dword_at_0.h"
#include "common/read_dword_at_0c.h"
#include "crt/atol.h"
#include "crt/malloc.h"
#include "digits/digits.h"
#include "draw/draw.h"
#include "graffiti/graffiti.h"
#include "math/math.h"
#include "matrix/matrix.h"
#include "media/media.h"
#include "media/nibble_decoder.h"
#include "model/model.h"
#include "motion/motion.h"
#include "objects/objects.h"
#include "common/key_search.h"
#include "progress/progress.h"
#include "random/random.h"
#include "render/render.h"
#include "rng.h"
#include "stage/anim_host.h"
#include "stage/device_slots.h"
#include "stage/ground.h"
#include "stage/handle_table.h"
#include "stage/id_table.h"
#include "stage/keyframes.h"
#include "stage/mesh_draw.h"
#include "stage/registry.h"
#include "stage/scene.h"
#include "stage/stage.h"
#include "task/task.h"
#include "text/text.h"
#include "xapi/heap.h"
#include "xapi/virtual_memory.h"

// A row of an override list as the native host's override: the function's adapter, call shape and compile-time
// bridge under the original's convention, all three from the one function and convention (make_game_override). The
// footprint and the lockstep-only reason are the hybrid host's A/B harness's, and are dropped here.
#define JSRF_NATIVE_CONV_CDECL ::xkrnl::CallConv::Cdecl
#define JSRF_NATIVE_CONV_FASTCALL ::xkrnl::CallConv::Fastcall
#define JSRF_NATIVE_CONV_STDCALL ::xkrnl::CallConv::Stdcall
#define JSRF_NATIVE_CONV_THISCALL ::xkrnl::CallConv::Thiscall
#define JSRF_ROW(kind, address, function, bytes, footprint, lockstep_only_reason)                               \
    ::native::make_game_override<&function, JSRF_NATIVE_CONV_##kind>(address, #function, bytes),
// A row that is off by default (spec M22-R2): documented in its list, selected by neither host.
#define JSRF_ROW_OFF(...)

namespace game {
namespace {

// Inside namespace game, so the lists' names (math::add, rng_seed) resolve as they do in game::rows. The areas in the
// hybrid host's table order (kAreas, game/hybrid/src/replacements.cpp).
std::vector<native::GameOverride> native_override_rows() {
    return {
#include "overrides/rng.inc"
#include "overrides/matrix.inc"
#include "overrides/math.inc"
#include "overrides/xapi.inc"
#include "overrides/crt.inc"
#include "overrides/progress.inc"
#include "overrides/media.inc"
#include "overrides/graffiti.inc"
#include "overrides/task.inc"
#include "overrides/text.inc"
#include "overrides/collision.inc"
#include "overrides/draw.inc"
#include "overrides/motion.inc"
#include "overrides/random.inc"
#include "overrides/digits.inc"
#include "overrides/objects.inc"
#include "overrides/render.inc"
#include "overrides/stage.inc"
#include "overrides/model.inc"
    };
}

}  // namespace
}  // namespace game

namespace native {

const std::vector<GameOverride>& game_overrides() {
    static const std::vector<GameOverride> rows = game::native_override_rows();
    return rows;
}

}  // namespace native
