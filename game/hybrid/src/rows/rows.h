#pragma once
// game::replacements()'s rows, one table per area (spec M12-D9), so that batches in different areas change different
// files. replacements.cpp concatenates them in a fixed order; replacement_areas() reports where each one landed.
#include <vector>

#include "game/hybrid/replacements.h"

namespace game::rows {

// A row of an area's override list (game/overrides/<area>.inc, spec M14-D11) as the hybrid host's replacement: the
// binding entry for the original's convention (CDECL, FASTCALL, STDCALL, THISCALL), with its footprint and the reason
// A/B cannot compare it (nullptr for none). Each area's table includes its list inside its initializer.
inline Replacement finish(Replacement row, FootprintFunction footprint, const char* lockstep_only_reason) {
    row.footprint = footprint;
    row.lockstep_only_reason = lockstep_only_reason;
    return row;
}
#define JSRF_ROW(kind, address, function, bytes, footprint, lockstep_only_reason) \
    ::game::rows::finish(JSRF_REPLACE_##kind(address, function, bytes), footprint, lockstep_only_reason),
// A row that is off by default (spec M22-R2): documented in its list, selected by neither host.
#define JSRF_ROW_OFF(...)

// Why A/B cannot compare a row that reserves, commits or frees kernel memory (directly, or through the heap or
// VirtualAlloc), or that relinks free lists (spec M11-D3); the hash compare of integration_diff checks it instead.
inline constexpr const char* kKernelCalls = "it reserves, commits or releases memory in the kernel, which A/B's "
                                            "snapshot cannot roll back";
inline constexpr const char* kFreeLists = "it relinks free-list neighbours anywhere in the heap, which no footprint "
                                          "can bound";

std::vector<Replacement> rng();        // rows/rng.cpp
std::vector<Replacement> matrix();     // rows/matrix.cpp
std::vector<Replacement> math();       // rows/math.cpp
std::vector<Replacement> xapi();       // rows/xapi.cpp
std::vector<Replacement> crt();        // rows/crt.cpp
std::vector<Replacement> progress();   // rows/progress.cpp
std::vector<Replacement> media();      // rows/media.cpp
std::vector<Replacement> graffiti();   // rows/graffiti.cpp
std::vector<Replacement> task();       // rows/task.cpp
std::vector<Replacement> text();       // rows/text.cpp
std::vector<Replacement> collision();  // rows/collision.cpp
std::vector<Replacement> draw();       // rows/draw.cpp
std::vector<Replacement> motion();     // rows/motion.cpp
std::vector<Replacement> random();     // rows/random.cpp
std::vector<Replacement> digits();     // rows/digits.cpp
std::vector<Replacement> objects();    // rows/objects.cpp
std::vector<Replacement> render();     // rows/render.cpp
std::vector<Replacement> stage();      // rows/stage.cpp
std::vector<Replacement> model();      // rows/model.cpp

}  // namespace game::rows
