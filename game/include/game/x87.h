#pragma once
// x87 sequences the original runs whose results no portable code reproduces bit for bit (spec M10-D2): the x87's
// transcendental instructions compute in its 64-bit extended format with its own algorithms. Each sequence the game
// uses is one function here, with a portable body. The hybrid host installs exact versions at boot (game_hybrid's
// install_exact_x87(), which runs the original instructions), so A/B there compares bit for bit; a native build runs
// the portable body.
//
// Arguments are doubles: the original computes them at the x87's 53-bit precision (the game's control word, set by
// the CRT at 0x0017DB1E; spec M9-D6 c), so a double holds them exactly.
#include <cstdint>
#include <array>
#include <cstddef>

namespace game::x87 {

// FLD y; FLD x; FPATAN; FMUL dword scale; FISTP: the angle of the point (x, y), from atan2(y, x) in radians, times
// `scale`, rounded to the nearest integer (ties to even; 0x80000000 when out of range). The game's binary angles use
// a scale of 65536 / 2pi. The portable body rounds the product in double, so it differs from the x87 only when the
// scaled angle lies within about 1e-11 of a half-integer (spec M10 R2).
int32_t atan2_to_angle(double y, double x, float scale);

// A sine and a cosine, each rounded to a float.
struct SinCos {
    float sin;
    float cos;
};

// FLD dword angle; FSINCOS; FSTP dword (the cosine, ST0); FSTP dword (the sine): the sine and cosine of an angle in
// radians, rounded to floats (spec M11-D7). FSINCOS computes in the 64-bit extended format whatever the control word's
// precision. The portable body rounds std::sin and std::cos of the angle, in double, to float; the two differ only when
// a result lies within about 2^-53 of a float rounding boundary, or where the platform's sine is not within an ulp.
SinCos sin_cos(float angle);

// The exact versions, one per sequence; a null entry runs the portable body.
struct ExactHooks {
    int32_t (*atan2_to_angle)(double y, double x, float scale) = nullptr;
    SinCos (*sin_cos)(float angle) = nullptr;
};
// Installs `hooks` (nullptr for the portable bodies). Called once at boot, before any game code runs.
void set_exact_hooks(const ExactHooks* hooks);
// The hooks installed, or nullptr.
const ExactHooks* exact_hooks();

// M15-D11: count portable library sequences and translated x87 bodies separately; exact hooks do not count.
enum class PortableSequence { Atan2ToAngle, SinCos, Fsin, Fcos, Fptan, Fpatan, F2xm1, Fyl2x, Fyl2xp1, Fscale, Fprem, Count };
constexpr size_t kPortableSequenceCount = size_t(PortableSequence::Count);
using PortableCounts = std::array<uint64_t, kPortableSequenceCount>;
// Configure/reset only before game threads start. Snapshot and recording are safe while they run.
void set_portable_counting(bool enabled);
void reset_portable_counts();
PortableCounts portable_counts();
const char* portable_sequence_name(PortableSequence sequence);
void record_portable_call(PortableSequence sequence);

}  // namespace game::x87
