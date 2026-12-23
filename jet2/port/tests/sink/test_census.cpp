#include <algorithm>
#include <cstring>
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
    CHECK(std::string(greater.compare) == ">");
    CHECK_FALSE(discard_facts("if (!(a >= r)) discard;").greater);
    CHECK(std::string(discard_facts("if (!(a >= r)) discard;").compare) == ">=");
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
    cutout.discard.bits = kAlphaTest;
    cutout.discard.greater = true;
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

TEST_CASE("census: the texture with the most indices kept for its alpha is described per program pair") {
    int texture = 0;
    CensusDraw cut;
    cut.program = 0xA;
    cut.vertex_program = 0x1;
    cut.discard.bits = kAlphaTest;
    cut.discard.greater = true;
    std::strcpy(cut.discard.compare, ">");
    cut.decision = AlphaDecision::kKeptTexture;
    cut.texture = &texture;
    cut.plain = true;
    cut.scale[0] = 1.0f;
    cut.scale[1] = 0.5f;
    cut.has_constants = true;
    cut.constants[0][3] = 0.25f;
    cut.has_grid = true;
    std::memset(cut.grid.smallest, 255, sizeof cut.grid.smallest);
    cut.grid.smallest[1][2] = 0;
    cut.indices = 90;
    CensusDraw other = cut;
    other.program = 0xB;
    other.coordinate = 9;
    other.has_constants = false;
    other.indices = 30;
    DrawCensus census;
    census.add(other);
    census.add(cut);
    census.add(cut);
    std::vector<std::string> lines;
    census.report(
        [](void* context, const char* line) { static_cast<std::vector<std::string>*>(context)->push_back(line); },
        &lines, 1);
    const auto has = [&](const std::string& text) {
        return std::any_of(lines.begin(), lines.end(),
                           [&](const std::string& line) { return line.find(text) != std::string::npos; });
    };
    CHECK(has("(most indices kept for its alpha): 3 draws 210 indices, 2 program pairs"));
    CHECK(has("gxm census   pair vs 0000000000000001 ps 000000000000000a: 2 draws 180 indices; coordinates computed; "
              "keeps a > 0/255; scale 1 0.5"));
    CHECK(has("gxm census   pair constants: c98 0 0 0 0.25; c99 0 0 0 0"));
    CHECK(has("gxm census   pair vs 0000000000000001 ps 000000000000000b: 1 draws 30 indices; coordinates ATTR9; "
              "keeps a > 0/255; scale 1 0.5"));
    CHECK(has("gxm census   grid row  1: ff ff 00 ff ff ff ff ff ff ff ff ff ff ff ff ff"));
}
