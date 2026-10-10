#include "game/x87.h"

#include <cmath>
#include <atomic>

#include "game/convert.h"

namespace game::x87 {
namespace {

const ExactHooks* g_hooks = nullptr;
bool g_counting = false;   // configured before game threads start (M15-D11)
std::array<std::atomic<uint64_t>, kPortableSequenceCount> g_counts{};
constexpr const char* kSequenceNames[] = {
    "atan2_to_angle", "sin_cos", "FSIN", "FCOS", "FPTAN", "FPATAN", "F2XM1", "FYL2X", "FYL2XP1", "FSCALE", "FPREM"
};
static_assert(sizeof(kSequenceNames) / sizeof(kSequenceNames[0]) == kPortableSequenceCount);

}  // namespace

void set_exact_hooks(const ExactHooks* hooks) {
    g_hooks = hooks;
}

const ExactHooks* exact_hooks() {
    return g_hooks;
}

void set_portable_counting(bool enabled) { g_counting = enabled; }
void reset_portable_counts() {
    for (auto& count : g_counts) count.store(0, std::memory_order_relaxed);
}
PortableCounts portable_counts() {
    PortableCounts result{};
    for (size_t i = 0; i < result.size(); ++i) result[i] = g_counts[i].load(std::memory_order_relaxed);
    return result;
}
const char* portable_sequence_name(PortableSequence sequence) {
    return size_t(sequence) < kPortableSequenceCount ? kSequenceNames[size_t(sequence)] : "unknown";
}
void record_portable_call(PortableSequence sequence) {
    if (g_counting) g_counts[size_t(sequence)].fetch_add(1, std::memory_order_relaxed);
}

int32_t atan2_to_angle(double y, double x, float scale) {
    if (g_hooks && g_hooks->atan2_to_angle) return g_hooks->atan2_to_angle(y, x, scale);
    record_portable_call(PortableSequence::Atan2ToAngle);
    // FPATAN returns atan(ST1 / ST0) in the quadrant of (ST0, ST1), which is std::atan2(y, x); FMUL rounds the product
    // at the control word's 53 bits, a double; FISTP rounds to an integer, ties to even.
    return round_to_int32(std::atan2(y, x) * double(scale));
}

SinCos sin_cos(float angle) {
    if (g_hooks && g_hooks->sin_cos) return g_hooks->sin_cos(angle);
    record_portable_call(PortableSequence::SinCos);
    // FLD of a dword is exact in a double; each FSTP dword rounds its result to a float.
    const double radians = angle;
    return {float(std::sin(radians)), float(std::cos(radians))};
}

}  // namespace game::x87
