#include <doctest/doctest.h>
#include <game/recomp/ops.h>
#include <game/x87.h>
#include <x87_profile.h>

TEST_CASE("native portable x87 profile counts each instruction and preserves its math result") {
    using namespace game::recomp;
    using namespace game::x87;
    struct Restore {
        const X87Ops* ops;
        ~Restore() { g_x87_ops = ops; set_portable_counting(false); }
    } restore{g_x87_ops};
    reset_portable_counts();
    set_portable_counting(true);
    g_x87_ops = &native::portable_x87_ops();
    CHECK(x87_fsin(0) == 0);
    CHECK(x87_fcos(0) == 1);
    CHECK(x87_fptan(0) == 0);
    CHECK(x87_fpatan(0, 1) == 0);
    CHECK(x87_f2xm1(1) == 1);
    CHECK(x87_fyl2x(8, 2) == 6);
    CHECK(x87_fyl2xp1(1, 2) == 2);
    CHECK(x87_fscale(3, 2.9) == 12);
    CHECK(x87_fprem(-9, 4) == -1);
    const auto counts = portable_counts();
    CHECK(counts[size_t(PortableSequence::Atan2ToAngle)] == 0);
    CHECK(counts[size_t(PortableSequence::SinCos)] == 0);
    for (size_t i = size_t(PortableSequence::Fsin); i < counts.size(); ++i) CHECK(counts[i] == 1);
}
