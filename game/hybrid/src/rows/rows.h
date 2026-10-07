#pragma once
// game::replacements()'s rows, one table per area (spec M12-D9), so that batches in different areas change different
// files. replacements.cpp concatenates them in a fixed order; replacement_areas() reports where each one landed.
#include <vector>

#include "game/hybrid/replacements.h"

namespace game::rows {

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

}  // namespace game::rows
