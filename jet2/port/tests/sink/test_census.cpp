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
    REQUIRE(lines.size() == 8);
    // the frame's draws in order, as runs of one pass type
    CHECK(lines[2] == "gxm census order (O opaque, o with discard, B blended, b with discard; draws a run): O1 o2 B1");
    lines.erase(lines.begin() + 2);
    // the pairs of programs that keep a test (this test's cutout carries no decision)
    CHECK(lines[6] == "gxm census kept pair vertex 0000000000000000 pixel 0000000000000022: 2 draws, 60 indices, "
                      "no test, opaque");
    lines.erase(lines.begin() + 6);
    CHECK(lines[4] == "gxm census pair vertex 0000000000000000 pixel 0000000000000011: 2 draws, 0 vertices, 60 indices");
    CHECK(lines[5] == "gxm census pair vertex 0000000000000000 pixel 0000000000000022: 2 draws, 0 vertices, 60 indices");
    CHECK(lines[1] ==
          "gxm census alpha test (draws/indices): no test 4/120, blended and kept: depth write 0, blend factors 0; "
          "triangle cells held by 0 geometries, 0 bytes");
    lines.erase(lines.begin() + 1);
    CHECK(lines[0] ==
          "gxm census of frame 7: 4 draws: opaque 1, opaque with discard 2, blended 1, blended with discard 0; blending turned "
          "off 0/0 indices (0 by region); no culling 0/0 indices; pass type changes 2 (1 from a discard); alpha test a>0 2, a>ref 0, other 0; alpha kill 0, clip 0; opaque discard writing depth 2; fragment program off 1; vertex outputs "
          "trimmed 0 draws, 0 vertices");
    CHECK(lines[1] == "gxm census program 0000000000000011: 2 draws (1 blended), 60 indices, discard bits 0");
    CHECK(lines[2] == "gxm census program 0000000000000022: 2 draws (0 blended), 60 indices, discard bits 1");
    lines.clear();
    census.report([](void*, const char*) {}, nullptr, 8);
}

TEST_CASE("census: what keeps the test in blended draws, and a long frame's order on several lines") {
    DrawCensus census;
    CensusDraw leaf;   // blended, keeps its test for a texture, writes depth
    leaf.program = 0x33;
    leaf.indices = 12;
    leaf.blended = true;
    leaf.discard.bits = kAlphaTest;
    leaf.discard.greater = true;
    leaf.decision = AlphaDecision::kKeptTexture;
    leaf.zero_alpha = ZeroAlpha::kWritesDepthOrStencil;
    CensusDraw shade = leaf;   // the same for its vertex colour, with another vertex program and more indices
    shade.decision = AlphaDecision::kKeptVertex;
    shade.vertex_program = 0xC3;
    shade.indices = 20;
    CensusDraw glass;
    glass.program = 0x44;
    glass.indices = 6;
    glass.blended = true;
    // 25 times leaf leaf, glass glass, shade shade: 51 runs, since a shade and the next leaf are one run of four.
    // A line of the order holds 40 runs.
    for (int i = 0; i < 25; ++i) {
        census.add(leaf);
        census.add(leaf);
        census.add(glass);
        census.add(glass);
        census.add(shade);
        census.add(shade);
    }
    std::vector<std::string> lines;
    census.report(
        [](void* context, const char* line) { static_cast<std::vector<std::string>*>(context)->push_back(line); },
        &lines, 9);
    const auto starts = [&](const char* text) {
        return std::find_if(lines.begin(), lines.end(),
                            [&](const std::string& line) { return line.rfind(text, 0) == 0; });
    };
    const auto kept = starts("gxm census blended draws that keep the test");
    REQUIRE(kept != lines.end());
    CHECK(*kept == "gxm census blended draws that keep the test (draws/indices): kept texture alpha 50/600, "
                   "kept vertex alpha 50/1000");
    // the pairs that keep a test, the one with the most indices first
    const auto pair = starts("gxm census kept pair");
    REQUIRE(pair != lines.end());
    CHECK(*pair == "gxm census kept pair vertex 00000000000000c3 pixel 0000000000000033: 50 draws, 1000 indices, "
                   "kept vertex alpha, blended");
    REQUIRE(pair + 1 != lines.end());
    CHECK(*(pair + 1) == "gxm census kept pair vertex 0000000000000000 pixel 0000000000000033: 50 draws, 600 indices, "
                         "kept texture alpha, blended");
    const auto order = starts("gxm census order");
    REQUIRE(order != lines.end());
    std::string first = "gxm census order (O opaque, o with discard, B blended, b with discard; draws a run): b2";
    for (int i = 0; i < 19; ++i) first += " B2 b4";
    first += " B2";
    CHECK(*order == first);
    REQUIRE(order + 1 != lines.end());
    CHECK(*(order + 1) == "gxm census order, continued: b4 B2 b4 B2 b4 B2 b4 B2 b4 B2 b2");
}

TEST_CASE("census: a draw whose triangles prove its test away has its own name and does not discard") {
    int texture = 0;
    CensusDraw draw;
    draw.program = 0x5;
    draw.indices = 30;
    draw.discard.bits = kAlphaTest;
    draw.discard.greater = true;
    draw.decision = AlphaDecision::kRemovedTriangles;
    draw.texture = &texture;
    DrawCensus census;
    census.add(draw);
    std::vector<std::string> lines;
    census.report(
        [](void* context, const char* line) { static_cast<std::vector<std::string>*>(context)->push_back(line); },
        &lines, 4);
    const auto has = [&](const std::string& text) {
        return std::any_of(lines.begin(), lines.end(),
                           [&](const std::string& line) { return line.find(text) != std::string::npos; });
    };
    CHECK(has("opaque 1, opaque with discard 0"));
    CHECK(has("gxm census alpha test (draws/indices): removed triangles 1/30,"));
    CHECK(has("1 draws 30 indices, 0 proven by region, 1 by triangles"));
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

TEST_CASE("census: draws left out for drawing nothing are in the alpha test line and in no other total") {
    DrawCensus census;
    CensusDraw opaque;
    opaque.program = 0x11;
    opaque.indices = 30;
    census.add(opaque);
    census.left_out(2, 24000);
    std::vector<std::string> lines;
    const auto keep = [](void* context, const char* line) {
        static_cast<std::vector<std::string>*>(context)->push_back(line);
    };
    census.report(keep, &lines, 3);
    REQUIRE(lines.size() >= 2);
    CHECK(lines[0].rfind("gxm census of frame 3: 1 draws: opaque 1,", 0) == 0);
    CHECK(lines[1] ==
          "gxm census alpha test (draws/indices): no test 1/30, draws nothing 2/24000, blended and kept: depth write 0, "
          "blend factors 0; triangle cells held by 0 geometries, 0 bytes");
    // a frame of nothing but draws left out is reported too, and the next one starts again
    lines.clear();
    census.left_out(1, 6);
    census.report(keep, &lines, 4);
    REQUIRE_FALSE(lines.empty());
    CHECK(lines[0].rfind("gxm census of frame 4: 0 draws:", 0) == 0);
    CHECK(lines[1].rfind("gxm census alpha test (draws/indices): draws nothing 1/6,", 0) == 0);
    lines.clear();
    census.report(keep, &lines, 5);
    CHECK(lines.empty());
}

TEST_CASE("census: a scene of few draws is written draw by draw, a longer one by its size") {
    DrawCensus census;
    CensusDraw counted;
    counted.indices = 6;
    SmallDraw quad;
    quad.vertex = 0xAB;
    quad.pixel = 0xCD;
    quad.pass = PassType::kBlended;
    quad.noblur = true;
    quad.indices = 6;
    quad.vertices = 4;
    quad.width[0] = 768;
    quad.height[0] = 580;
    quad.source = 5;
    quad.destination = 6;
    quad.has_box = true;
    quad.box[0] = -0.5f;
    quad.box[1] = 0;
    quad.box[2] = 639.5f;
    quad.box[3] = 480;
    census.add(counted);
    census.add_small(quad);   // before any scene: belongs to none
    census.scene_began(960, 544);
    census.add_small(quad);
    census.scene_began(768, 580);
    for (int i = 0; i < 41; ++i) census.add_small(quad);
    std::vector<std::string> lines;
    const auto log = [](void* context, const char* line) {
        const std::string text = line;
        if (text.find("census scene") != std::string::npos)
            static_cast<std::vector<std::string>*>(context)->push_back(text);
    };
    census.report(log, &lines, 1);
    REQUIRE(lines.size() == 3);
    CHECK(lines[0] == "gxm census scene 0: 960x544, 1 draws");
    CHECK(lines[1] == "gxm census scene 0 draw 0: vertex 00000000000000ab pixel 00000000000000cd noblur, blended 5/6, "
                      "4 vertices, 6 indices, t0 768x580, x -0.5 to 639.5, y 0.0 to 480.0");
    CHECK(lines[2] == "gxm census scene 1: 768x580, 41 draws");
    // the next counted frame starts empty
    lines.clear();
    census.add(counted);
    census.report(log, &lines, 2);
    CHECK(lines.empty());
}
