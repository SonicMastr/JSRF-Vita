#include "game_overrides.h"

#include "typed_game_row.h"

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
#include "motion/motion.h"
#include "common/key_search.h"
#include "progress/progress.h"
#include "random/random.h"
#include "rng.h"
#include "task/task.h"
#include "text/text.h"
#include "xapi/heap.h"
#include "xapi/virtual_memory.h"

// A row of an override list as the native host's override: the function's adapter, call shape and compile-time
// bridge under the original's convention. The footprint and the lockstep-only reason are the hybrid host's A/B
// harness's, and are dropped here.
#define JSRF_NATIVE_CONV_CDECL ::xkrnl::CallConv::Cdecl
#define JSRF_NATIVE_CONV_FASTCALL ::xkrnl::CallConv::Fastcall
#define JSRF_NATIVE_CONV_STDCALL ::xkrnl::CallConv::Stdcall
#define JSRF_NATIVE_CONV_THISCALL ::xkrnl::CallConv::Thiscall
#define JSRF_ROW(kind, address, function, bytes, footprint, lockstep_only_reason)                               \
    ::native::GameOverride{address, #function, bytes,                                                       \
                           ::xkrnl::portable_adapter<&function, JSRF_NATIVE_CONV_##kind>(),                \
                           ::xkrnl::portable_call_shape<&function, JSRF_NATIVE_CONV_##kind>(),            \
                           &::native::run_typed_game_row<&function, JSRF_NATIVE_CONV_##kind>},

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
