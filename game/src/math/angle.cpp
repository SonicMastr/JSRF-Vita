// The math library's angle functions (spec M10 §4, Task 6): sine, cosine and tangent from the angle table, and angles
// from asin, acos and atan2 through the x87 seam (spec M10-D2), which the hybrid host makes exact. Binary angles have
// 65,536 units to a turn, and the table holds 4,096 (sin, cos) float pairs.
#include <cmath>
#include <cstdint>

#include "game/float4.h"
#include "game/global.h"
#include "game/x87.h"
#include "math/math.h"
#include "split/split.h"

namespace game::math {
namespace {

// The scales the angle functions multiply radians by (FMUL dword): XBE data, read where the original reads them.
constexpr xmem::GuestAddr kAsinScale = 0x001E0EA0;
constexpr xmem::GuestAddr kAcosScale = 0x001E0EA4;
constexpr xmem::GuestAddr kAtan2Scale = 0x001E0EA8;

// The state 0x0014CAF0 fills in and 0x0014CB20 reads back.
constexpr xmem::GuestAddr kSavedTable = 0x00264BA8;
constexpr uint32_t kSavedTag = 0x00000200;
constexpr uint32_t kOk = 0x00000000, kFail = 0x80004005, kInvalidArgument = 0x80070057, kUnexpected = 0x8000FFFF;

// AND ECX,0xFFFF; SAR ECX,4: the entry of the angle's low 16 bits, one per 16 units.
xmem::GuestAddr entry_of(int32_t angle) {
    return global<xmem::GuestAddr>(kAngleTable) + ((uint32_t(angle) & 0xFFFF) >> 4) * 8;
}

// FISTP [0x00264BB4]; MOV EAX,[0x00264BB4]: the angle is stored, then returned (the split worker's copy on it, spec
// M25-D1).
int32_t return_angle(int32_t angle) {
    split::module_store(kResult, angle);
    return angle;
}

}  // namespace

float sin_of(int32_t angle) {
    return *xmem::host<float>(entry_of(angle));
}

float cos_of(int32_t angle) {
    return *xmem::host<float>(entry_of(angle) + 4);
}

// MOVSS of the sine, RCPSS of the cosine (spec M10-D1), MULSS.
float tan_of(int32_t angle) {
    const float t = sin_of(angle) * reciprocal_estimate(cos_of(angle));
    split::module_store(kResult, t);
    return t;
}

// FLD x; FLD1; FLD ST(1); FMUL ST,ST; FSUBP; FSQRT: sqrt(1 - x*x) at 53 bits (x*x is exact in a double, the
// subtraction and the root round as the x87's do at that precision). Then FPATAN of (x, that): asin(x).
int32_t asin_to_angle(float x) {
    const double side = std::sqrt(1.0 - double(x) * double(x));
    return return_angle(x87::atan2_to_angle(x, side, global<float>(kAsinScale)));
}

// The same with FXCH before FPATAN: atan2(sqrt(1 - x*x), x), acos(x).
int32_t acos_to_angle(float x) {
    const double side = std::sqrt(1.0 - double(x) * double(x));
    return return_angle(x87::atan2_to_angle(side, x, global<float>(kAcosScale)));
}

// FLD y (the first argument, which FPATAN takes as ST1); FLD x; FPATAN: atan2(y, x).
int32_t atan2_angle(float y, float x) {
    return return_angle(x87::atan2_to_angle(y, x, global<float>(kAtan2Scale)));
}

// Fills the 12 bytes at 0x00264BA8 (the tag, the table's address and the dword at 0x00264BD4) and returns them.
AngleTableState* save_angle_table() {
    split::refuse_on_worker("math::save_angle_table (0x0014CAF0)");
    AngleTableState& saved = global<AngleTableState>(kSavedTable);
    saved.table = global<xmem::GuestAddr>(kAngleTable);
    saved.tag = kSavedTag;
    saved.extra = global<uint32_t>(kTableExtra);
    return &saved;
}

// CMP WORD [EAX+2],0 (E_UNEXPECTED), CMP BYTE [EAX+1],2 (E_FAIL), then a null table is E_INVALIDARG. Only the table's
// address is put back; the third dword is not.
uint32_t restore_angle_table(const AngleTableState* saved) {
    split::refuse_on_worker("math::restore_angle_table (0x0014CB20)");
    if ((saved->tag >> 16) != 0) return kUnexpected;
    if (((saved->tag >> 8) & 0xFF) != 2) return kFail;
    if (saved->table == 0) return kInvalidArgument;
    global<xmem::GuestAddr>(kAngleTable) = saved->table;
    return kOk;
}

}  // namespace game::math
