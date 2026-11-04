// The angle table (spec M11 §4 item 10): 4,096 (sin, cos) float pairs, one per 16 units of the game's binary angles
// (65,536 to a turn), in memory of its own from XAPI's VirtualAlloc. 0x0014CAA0 creates it when the game starts and
// 0x0014CAD0 frees it; sin_of and cos_of (angle.cpp) read it. The sines and cosines come from the x87's FSINCOS through
// the seam of spec M11-D7, which the hybrid host makes exact.
#include <cstdint>

#include "game/global.h"
#include "game/x87.h"
#include "math/math.h"
#include "split/split.h"
#include "xapi/virtual_memory.h"

namespace game::math {
namespace {

constexpr uint32_t kTableBytes = 4096 * 8;
constexpr uint32_t kOk = 0x00000000;
constexpr uint32_t kOutOfMemory = 0x8007000E;   // E_OUTOFMEMORY

// The radians of one binary-angle unit over pi: the float 2^-15 at 0x001CB0EC (FMUL dword), XBE data read where the
// original reads it.
constexpr xmem::GuestAddr kUnitOverPi = 0x001CB0EC;

// The snaps of 0x0014C98E-0x0014C9F8 (and again for the cosine, 0x0014C9FE-0x0014CA68): a value strictly between the
// two bounds becomes the third float. The bounds are 2^-23 either side of 0, 1 and -1, in the XBE's data. Each test is
// FCOM upper; TEST AH,5; JP (on to the next unless below), then FCOM lower; TEST AH,0x41; JNZ (unless above), so a NaN
// passes all three unchanged.
struct Snap {
    xmem::GuestAddr upper;
    xmem::GuestAddr lower;
    xmem::GuestAddr value;
};
constexpr Snap kSnaps[] = {
    {0x001E0EC0, 0x001E0EBC, 0x001C43D0},   // 2^-23 and -2^-23: 0.0
    {0x001E0EB8, 0x001E0EB4, 0x001C4578},   // 1 + 2^-23 and 1 - 2^-23: 1.0
    {0x001E0EB0, 0x001E0EAC, 0x001C4574},   // -(1 - 2^-23) and -(1 + 2^-23): -1.0
};

float snap(float value) {
    for (const Snap& s : kSnaps)
        if (value < global<float>(s.upper) && value > global<float>(s.lower)) return global<float>(s.value);
    return value;
}

}  // namespace

// 0x0014C910. For each multiple of 16 below 0x10000: FILD of it (a signed dword, never negative, so the FADD of 2^32
// that would correct a negative one never runs), FMUL dword of pi (FLDPI stored as a float, 0x40490FDB), FMUL dword of
// 2^-15, FSTP dword. At the control word's 53 bits both products are exact (16 bits times 24), so the angle is the
// exact value rounded once to a float. Then FSINCOS of it, each result stored as a float and snapped. The table's
// address is stored only when it is complete.
uint32_t build_angle_table() {
    split::refuse_on_worker("math::build_angle_table (0x0014C910)");
    const xmem::GuestAddr table = xapi::virtual_alloc(0, kTableBytes, xapi::kMemCommit | xapi::kMemReserve,
                                                      xapi::kPageReadWrite);
    if (table == 0) return kOutOfMemory;
    const float pi = 3.14159265358979323846f;
    const double unit_over_pi = global<float>(kUnitOverPi);
    float* entry = xmem::host<float>(table);
    for (uint32_t angle = 0; angle < 0x10000; angle += 16, entry += 2) {
        const float radians = float(double(angle) * double(pi) * unit_over_pi);
        const x87::SinCos result = x87::sin_cos(radians);
        entry[0] = snap(result.sin);
        entry[1] = snap(result.cos);
    }
    global<xmem::GuestAddr>(kAngleTable) = table;
    return kOk;
}

// 0x0014CAA0. When the table is built, the eight dwords from the result dword 0x00264BB4 (REP STOSD) and the dword at
// 0x00264BD4 are cleared. EAX is 0 then (the value REP STOSD stored), the build's failure otherwise.
uint32_t create_angle_table() {
    const uint32_t result = build_angle_table();
    if (int32_t(result) < 0) return result;
    for (uint32_t i = 0; i < 8; ++i) global<uint32_t>(kResult + 4 * i) = 0;
    global<uint32_t>(kTableExtra) = 0;
    return kOk;
}

// 0x0014CAD0: VirtualFree(table, 0, MEM_RELEASE), whatever the table's address, then the address is cleared.
uint32_t free_angle_table() {
    split::refuse_on_worker("math::free_angle_table (0x0014CAD0)");
    const uint32_t freed = xapi::virtual_free(global<xmem::GuestAddr>(kAngleTable), 0, xapi::kMemRelease);
    global<xmem::GuestAddr>(kAngleTable) = 0;
    return freed;
}

}  // namespace game::math
