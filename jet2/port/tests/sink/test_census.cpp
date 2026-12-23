#include <string>
#include <vector>

#include "doctest.h"
#include "draw_census.h"

using namespace jet2::gxm;

TEST_CASE("census: why a program discards is read off its source") {
    CHECK(discard_facts("return result;").bits == 0);
    const DiscardFacts greater = discard_facts("\tint a = (int)round(x), r = 0;\n\tif (!(a > r)) discard;\n");
    CHECK(greater.bits == kAlphaTest);
    CHECK(greater.greater);
    CHECK_FALSE(discard_facts("if (!(a >= r)) discard;").greater);
    CHECK(discard_facts("if (t1.a == 0) discard;").bits == kAlphaKill);
    CHECK(discard_facts("clip(i.t2.x);").bits == kClipPlane);
}

TEST_CASE("census: a frame's draws by pass type and the programs used most") {
    DrawCensus census;
    CensusDraw opaque;
    opaque.program = 0x11;
    opaque.indices = 30;
    CensusDraw cutout = opaque;
    cutout.program = 0x22;
    cutout.discard = {kAlphaTest, true};
    cutout.depth_write = true;
    CensusDraw glass = opaque;
    glass.blended = true;
    glass.fragment_off = true;
    census.add(opaque);
    census.add(cutout);
    census.add(cutout);
    census.add(glass);
    std::vector<std::string> lines;
    census.report(
        [](void* context, const char* line) { static_cast<std::vector<std::string>*>(context)->push_back(line); },
        &lines, 7);
    REQUIRE(lines.size() == 4);
    CHECK(lines[1] ==
          "gxm census alpha test (draws/indices): no test 4/120, blended and kept: depth write 0, blend factors 0");
    lines.erase(lines.begin() + 1);
    CHECK(lines[0] ==
          "gxm census of frame 7: 4 draws: opaque 1, opaque with discard 2, blended 1, blended with discard 0; blending turned "
          "off 0/0 indices; no culling 0/0 indices; pass type changes 2; alpha test a>0 2, a>ref 0, other 0; alpha kill 0, clip 0; opaque discard writing depth 2; fragment program off 1");
    CHECK(lines[1] == "gxm census program 0000000000000011: 2 draws (1 blended), 60 indices, discard bits 0");
    CHECK(lines[2] == "gxm census program 0000000000000022: 2 draws (0 blended), 60 indices, discard bits 1");
    lines.clear();
    census.report([](void*, const char*) {}, nullptr, 8);
}
