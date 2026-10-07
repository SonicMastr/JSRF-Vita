// The seeded random generator (0x00066950), on guest memory holding its scale (0x001CB0EC) and a state at 0x00251F28.
#include <doctest/doctest.h>

#include <cstdint>

#include "guest_memory.h"
#include "random/random.h"

using test_support::GuestMemory;

TEST_CASE("random: next_fraction steps state * 0x8D + 0x3CB, keeps 15 bits and scales them by 2^-15") {
    namespace r = game::random;
    GuestMemory f(0x001CB000, 0x00252000);
    f.at<uint32_t>(r::kScale) = 0x38000000;   // 2^-15
    r::Generator& g = f.at<r::Generator>(0x00251F28);

    g.state = 0;
    CHECK(r::next_fraction(&g) == 971.0 / 32768.0);   // 0x3CB
    CHECK(g.state == 0x3CBu);
    g.state = 0xFFFFFFFF;                             // the multiply wraps: 0xFFFFFF73 + 0x3CB = 0x1_0000033E
    CHECK(r::next_fraction(&g) == 830.0 / 32768.0);
    CHECK(g.state == 0x33Eu);
    g.state = 0x12345678;                             // 0x06D3A3E3 before the mask
    CHECK(r::next_fraction(&g) == 9187.0 / 32768.0);
    CHECK(g.state == 0x23E3u);

    f.at<float>(r::kScale) = 0.1f;   // the scale is read from the XBE's data, unrounded product in ST0
    g.state = 0;
    CHECK(r::next_fraction(&g) == 971.0 * double(0.1f));
}
