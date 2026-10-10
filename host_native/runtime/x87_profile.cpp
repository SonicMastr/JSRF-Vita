#include "x87_profile.h"
#include <game/recomp/ops.h>
#include <game/x87.h>

namespace native {
namespace {
using game::x87::PortableSequence;
using game::x87::record_portable_call;
// Keep these expressions identical to game/recomp/ops.h's null-hook bodies (M13-D12, M15-D11).
double fsin(double v) { record_portable_call(PortableSequence::Fsin); return std::sin(v); }
double fcos(double v) { record_portable_call(PortableSequence::Fcos); return std::cos(v); }
double fptan(double v) { record_portable_call(PortableSequence::Fptan); return std::tan(v); }
double fpatan(double y, double x) { record_portable_call(PortableSequence::Fpatan); return std::atan2(y, x); }
double f2xm1(double v) { record_portable_call(PortableSequence::F2xm1); return std::exp2(v) - 1.0; }
double fyl2x(double x, double y) { record_portable_call(PortableSequence::Fyl2x); return y * std::log2(x); }
double fyl2xp1(double x, double y) {
    record_portable_call(PortableSequence::Fyl2xp1); return y * (std::log1p(x) / std::log(2.0));
}
double fscale(double v, double scale) {
    record_portable_call(PortableSequence::Fscale); return std::ldexp(v, int(std::trunc(scale)));
}
double fprem(double a, double b) { record_portable_call(PortableSequence::Fprem); return std::fmod(a, b); }
}
const game::recomp::X87Ops& portable_x87_ops() {
    static const game::recomp::X87Ops ops{&fsin, &fcos, &fptan, &fpatan, &f2xm1, &fyl2x, &fyl2xp1, &fscale, &fprem};
    return ops;
}
}  // namespace native
