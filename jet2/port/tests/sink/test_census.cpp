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
    REQUIRE(lines.size() == 6);
    CHECK(lines[4] == "gxm census pair vertex 0000000000000000 pixel 0000000000000011: 2 draws, 0 vertices, 60 indices");
    CHECK(lines[5] == "gxm census pair vertex 0000000000000000 pixel 0000000000000022: 2 draws, 0 vertices, 60 indices");
    CHECK(lines[1] ==
          "gxm census alpha test (draws/indices): no test 4/120, blended and kept: depth write 0, blend factors 0");
    lines.erase(lines.begin() + 1);
    CHECK(lines[0] ==
          "gxm census of frame 7: 4 draws: opaque 1, opaque with discard 2, blended 1, blended with discard 0; blending turned "
          "off 0/0 indices; no culling 0/0 indices; pass type changes 2; alpha test a>0 2, a>ref 0, other 0; alpha kill 0, clip 0; opaque discard writing depth 2; fragment program off 1; vertex outputs "
          "trimmed 0 draws, 0 vertices");
    CHECK(lines[1] == "gxm census program 0000000000000011: 2 draws (1 blended), 60 indices, discard bits 0");
    CHECK(lines[2] == "gxm census program 0000000000000022: 2 draws (0 blended), 60 indices, discard bits 1");
    lines.clear();
    census.report([](void*, const char*) {}, nullptr, 8);
}

TEST_CASE("census: the draws whose vertex program was trimmed, and their vertices") {
    DrawCensus census;
    CensusDraw whole;
    whole.vertices = 100;
    CensusDraw trimmed = whole;
    trimmed.vertex_trimmed = true;
    trimmed.vertices = 40;
    census.add(whole);
    census.add(trimmed);
    census.add(trimmed);
    std::vector<std::string> lines;
    const auto keep = [](void* context, const char* line) {
        static_cast<std::vector<std::string>*>(context)->push_back(line);
    };
    census.report(keep, &lines, 7);
    CHECK(lines.at(0).find("; vertex outputs trimmed 2 draws, 80 vertices") != std::string::npos);
    lines.clear();
    census.add(whole);   // the next frame counts from nothing
    census.report(keep, &lines, 8);
    CHECK(lines.at(0).find("; vertex outputs trimmed 0 draws, 0 vertices") != std::string::npos);
}

TEST_CASE("census: the pairs of programs that shade the most vertices, the busiest first") {
    DrawCensus census;
    CensusDraw small;
    small.program = 0x11;
    small.vertex_program = 0xA1;
    small.vertices = 100;
    small.indices = 300;
    CensusDraw large = small;
    large.vertex_program = 0xB2;
    large.vertices = 500;
    large.indices = 900;
    census.add(small);
    census.add(small);
    census.add(large);
    std::vector<std::string> lines;
    census.report(
        [](void* context, const char* line) { static_cast<std::vector<std::string>*>(context)->push_back(line); },
        &lines, 9);
    std::vector<std::string> pairs;
    for (const std::string& line : lines)
        if (line.rfind("gxm census pair ", 0) == 0) pairs.push_back(line);
    REQUIRE(pairs.size() == 2);
    CHECK(pairs[0] == "gxm census pair vertex 00000000000000b2 pixel 0000000000000011: 1 draws, 500 vertices, 900 indices");
    CHECK(pairs[1] == "gxm census pair vertex 00000000000000a1 pixel 0000000000000011: 2 draws, 200 vertices, 600 indices");
}

TEST_CASE("census: no more than eight pairs are listed") {
    DrawCensus census;
    for (uint64_t i = 0; i < 12; ++i) {
        CensusDraw draw;
        draw.program = 0x11;
        draw.vertex_program = 0x100 + i;
        draw.vertices = static_cast<uint32_t>(10 * (i + 1));
        census.add(draw);
    }
    std::vector<std::string> lines;
    census.report(
        [](void* context, const char* line) { static_cast<std::vector<std::string>*>(context)->push_back(line); },
        &lines, 9);
    int pairs = 0;
    for (const std::string& line : lines) pairs += line.rfind("gxm census pair ", 0) == 0;
    CHECK(pairs == 8);
    CHECK(std::find(lines.begin(), lines.end(),
                    "gxm census pair vertex 000000000000010b pixel 0000000000000011: 1 draws, 120 vertices, 0 indices") !=
          lines.end());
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
