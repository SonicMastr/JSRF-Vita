// view_cull.h: a kept draw that lies wholly outside the picture. The boxes by hand are in a picture whose way back to
// clip space is the identity; the property test runs the float arithmetic of the GPU's path (the program, the
// screen-space end and host/shaders.cpp's epilogue) on points of boxes and asks that every point is outside where the
// test says so.
#include "doctest.h"

#include <math.h>
#include <string.h>

#include <string>
#include <vector>

#include "options.h"
#include "program_words.h"
#include "view_cull.h"

using namespace jet2::device;
using namespace program_words;

namespace {

// A 640x480 picture: X = r12.x, Y = r12.y, W = r12.w.
ScreenMap identity_map() {
    ScreenMap map = {};
    const float screen[4] = { 2.0f / 640, 2.0f / 480, 1, 0 };
    const float row58[4] = { 320, -240, 1, 0 }, row59[4] = { 320, 240, 0, 0 };
    memcpy(map.screen, screen, 16);
    memcpy(map.row58, row58, 16);
    memcpy(map.row59, row59, 16);
    return map;
}

AffineLane row(float a, float b, float c, float d, float e) {
    AffineLane lane = { { a, b, c, d, e }, { fabsf(a), fabsf(b), fabsf(c), fabsf(d), fabsf(e) } };
    return lane;
}

// x, y and 1 of the box as X, Y and W; with w_from_z, z as W.
AffineResult identity_rows(bool w_from_z = false) {
    AffineResult rows;
    rows.failure = AffineFailure::kNone;
    rows.x = row(1, 0, 0, 0, 0);
    rows.y = row(0, 1, 0, 0, 0);
    rows.w = w_from_z ? row(0, 0, 1, 0, 0) : row(0, 0, 0, 0, 1);
    return rows;
}

std::vector<float> corners_of(float x0, float x1, float y0, float y1, float z0, float z1) {
    std::vector<float> v;
    for (int i = 0; i < 8; i++) {
        v.push_back(i & 1 ? x1 : x0);
        v.push_back(i & 2 ? y1 : y0);
        v.push_back(i & 4 ? z1 : z0);
        v.push_back(1);
    }
    return v;
}

GeometryBounds bounds_of(const std::vector<float> & vertices, uint16_t attributes = 1) {
    GeometryBounds bounds;
    uint32_t width = 0;
    for (int i = 0; i < 16; i++)
        if (attributes & (1 << i)) width += 4;
    bound_geometry(bounds, vertices.data(), width ? uint32_t(vertices.size() / width) : 0, attributes);
    return bounds;
}

GeometryBounds box(float x0, float x1, float y0, float y1, float z0 = 0, float z1 = 0) {
    return bounds_of(corners_of(x0, x1, y0, y1, z0, z1));
}

CullVerdict judged(const GeometryBounds & bounds, bool w_from_z = false) {
    return judge_box(identity_rows(w_from_z), bounds, identity_map());
}

}  // namespace

TEST_CASE("a box wholly past one side of the picture is outside on that side") {
    CHECK(judged(box(2, 3, -0.5f, 0.5f)) == CullVerdict::kRight);
    CHECK(judged(box(-3, -2, -0.5f, 0.5f)) == CullVerdict::kLeft);
    CHECK(judged(box(-0.5f, 0.5f, 2, 3)) == CullVerdict::kTop);
    CHECK(judged(box(-0.5f, 0.5f, -3, -2)) == CullVerdict::kBottom);
    CHECK(judged(box(-3, 3, 2, 3)) == CullVerdict::kTop);   // wider than the picture and above it
}

TEST_CASE("a box that reaches into the picture from any side is kept") {
    CHECK(judged(box(0.5f, 3, -0.5f, 0.5f)) == CullVerdict::kKept);
    CHECK(judged(box(-3, -0.5f, -0.5f, 0.5f)) == CullVerdict::kKept);
    CHECK(judged(box(-0.5f, 0.5f, 0.5f, 3)) == CullVerdict::kKept);
    CHECK(judged(box(-0.5f, 0.5f, -3, -0.5f)) == CullVerdict::kKept);
    CHECK(judged(box(-3, 3, -3, 3)) == CullVerdict::kKept);
}

TEST_CASE("a box outside by less than the margin is kept") {
    CHECK(judged(box(1.02f, 3, -0.5f, 0.5f)) == CullVerdict::kKept);     // 1 + 1/32 is 1.03125
    CHECK(judged(box(1.05f, 3, -0.5f, 0.5f)) == CullVerdict::kRight);
    CHECK(judged(box(-3, -1.02f, -0.5f, 0.5f)) == CullVerdict::kKept);
    CHECK(judged(box(-0.5f, 0.5f, 1.02f, 3)) == CullVerdict::kKept);
    CHECK(judged(box(-0.5f, 0.5f, -3, -1.02f)) == CullVerdict::kKept);
}

TEST_CASE("a box wholly behind the eye is outside, one that crosses it is not left out") {
    CHECK(judged(box(-1, 1, -1, 1, -3, -2), true) == CullVerdict::kBehind);
    // crossing: even far past the right side nothing is proven
    CHECK(judged(box(5, 6, -0.5f, 0.5f, -1, 1), true) == CullVerdict::kCrossing);
    // every w is positive, but not clear of the eye
    CHECK(judged(box(5, 6, -0.5f, 0.5f, 0.0001f, 1), true) == CullVerdict::kCrossing);
    CHECK(judged(box(5, 6, -0.5f, 0.5f, -1, -0.0001f), true) == CullVerdict::kCrossing);
    CHECK(judged(box(5, 6, -0.5f, 0.5f, 0.01f, 1), true) == CullVerdict::kRight);
}

TEST_CASE("what is not a finite number is never proven") {
    const ScreenMap map = identity_map();
    AffineResult rows = identity_rows();
    rows.x.k[4] = NAN;
    CHECK(judge_box(rows, box(2, 3, 0, 1), map) == CullVerdict::kNotFinite);
    rows = identity_rows();
    rows.y.m[1] = INFINITY;
    CHECK(judge_box(rows, box(2, 3, 0, 1), map) == CullVerdict::kNotFinite);
    ScreenMap broken = map;
    broken.row58[0] = INFINITY;
    CHECK(judge_box(identity_rows(), box(2, 3, 0, 1), broken) == CullVerdict::kNotFinite);
    broken = map;
    broken.screen[2] = NAN;
    CHECK(judge_box(identity_rows(), box(2, 3, 0, 1), broken) == CullVerdict::kNotFinite);
    rows = identity_rows();
    rows.w = row(0, 0, 0, 0, 1e16f);
    CHECK(judge_box(rows, box(2e16f, 3e16f, 0, 1), map) == CullVerdict::kNotFinite);
}

TEST_CASE("a geometry's box holds its positions, and there is none for a NaN, an infinity or a w that is not 1") {
    std::vector<float> v = corners_of(-1, 2, -3, 4, -5, 6);
    GeometryBounds b = bounds_of(v);
    REQUIRE(b.box);
    CHECK(b.position == 0);
    CHECK(b.lo[0] == -1);
    CHECK(b.hi[0] == 2);
    CHECK(b.lo[1] == -3);
    CHECK(b.hi[1] == 4);
    CHECK(b.lo[2] == -5);
    CHECK(b.hi[2] == 6);
    for (float bad : { NAN, INFINITY, -INFINITY }) {
        std::vector<float> w = v;
        w[13] = bad;   // a y
        CHECK_FALSE(bounds_of(w).box);
        CHECK(judge_draw(CullDraw{}) == CullVerdict::kNoProgram);
    }
    v[4 * 5 + 3] = 2;   // the fifth vertex's w
    CHECK_FALSE(bounds_of(v).box);
}

TEST_CASE("the lanes of other attributes that are the same at every vertex are known, and their first vertex kept") {
    // v0 and v3: v3.x and v3.z are the same everywhere, y and w change
    std::vector<float> v;
    for (int n = 0; n < 3; n++) {
        const float position[4] = { float(n), 2 * float(n), 0, 1 };
        const float other[4] = { 5, float(n), 7, -float(n) };
        v.insert(v.end(), position, position + 4);
        v.insert(v.end(), other, other + 4);
    }
    const GeometryBounds b = bounds_of(v, 1 | 8);
    REQUIRE(b.box);
    CHECK(b.position == 0);
    CHECK((b.same >> (4 * 3) & 15) == 0x5);
    CHECK((b.same & 15) == 0xC);   // v0's z and w
    REQUIRE(b.first.size() == 8);
    CHECK(b.first[4] == 5);
    CHECK(b.first[6] == 7);
}

TEST_CASE("without v0 the position is the lowest attribute") {
    std::vector<float> v;
    for (int n = 0; n < 2; n++) {
        const float position[4] = { float(n), 0, 0, 1 };
        v.insert(v.end(), position, position + 4);
    }
    const GeometryBounds b = bounds_of(v, 1 << 2);
    REQUIRE(b.box);
    CHECK(b.position == 2);
    CHECK_FALSE(bounds_of({}, 0).box);
}

// ---- a draw --------------------------------------------------------------------------------------------------

namespace {

// r12 = v0 . c[0..3], then the screen-space end.
struct Draw {
    PositionProgram program;
    GeometryBounds bounds;
    float c[192][4] = {};
    float vertex_data[16][4] = {};
    CullDraw draw;

    Draw() {
        std::vector<uint32_t> words;
        for (uint32_t lane = 0; lane < 4; lane++) {
            Instruction i;
            i.mac = kDp4;
            i.a = input();
            i.b = constant();
            i.constant = lane;
            i.temp = 12;
            i.mac_mask = 8u >> lane;
            append(words, i);
        }
        append_screen_end(words);
        program.build(words.data(), uint32_t(words.size() / 4));
        for (int lane = 0; lane < 4; lane++) c[lane][lane] = 1;   // the identity
        bounds = box(2, 3, -0.5f, 0.5f);
        draw.program = &program;
        draw.bounds = &bounds;
        draw.constants = c;
        draw.vertex_data = vertex_data;
        draw.map = identity_map();
        draw.triangles = draw.whole_picture = true;
        draw.indices = 36;
    }
};

}  // namespace

TEST_CASE("a draw is judged by its program's rows and its box, and says why it was not tried") {
    Draw d;
    CHECK(judge_draw(d.draw) == CullVerdict::kRight);
    d.c[0][3] = -3;   // moved left by 3: x in [-1, 0]
    CHECK(judge_draw(d.draw) == CullVerdict::kKept);
    d.c[0][3] = 0;

    CullDraw draw = d.draw;
    draw.program = nullptr;
    CHECK(judge_draw(draw) == CullVerdict::kNoProgram);
    draw = d.draw;
    draw.triangles = false;
    CHECK(judge_draw(draw) == CullVerdict::kNotTriangles);
    draw = d.draw;
    draw.whole_picture = false;
    CHECK(judge_draw(draw) == CullVerdict::kPlaced);
    draw = d.draw;
    draw.feedback = true;
    CHECK(judge_draw(draw) == CullVerdict::kFeedback);
    draw = d.draw;
    draw.bounds = nullptr;
    CHECK(judge_draw(draw) == CullVerdict::kNoBox);
    GeometryBounds none;
    draw.bounds = &none;
    CHECK(judge_draw(draw) == CullVerdict::kNoBox);
    PositionProgram empty;
    empty.build(nullptr, 0);
    draw = d.draw;
    draw.program = &empty;
    CHECK(judge_draw(draw) == CullVerdict::kEnd);
}

TEST_CASE("an attribute that changes is another input, one that is the same is used as its number") {
    Draw d;
    // r12.x = v0.x + v3.x * c4.x
    std::vector<uint32_t> words;
    Instruction scaled;
    scaled.mac = kMul;
    scaled.a = input(swizzle(0, 0, 0, 0));
    scaled.input = 3;
    scaled.b = constant(swizzle(0, 0, 0, 0));
    scaled.constant = 4;
    scaled.temp = 0;
    scaled.mac_mask = 8;   // r0.x only: y, z and w of r0 stay 0
    append(words, scaled);
    Instruction sum;
    sum.mac = kAdd;
    sum.a = input();
    sum.c = temp(0);
    sum.temp = 12;
    sum.mac_mask = kAll;
    append(words, sum);
    append_screen_end(words);
    PositionProgram program;
    program.build(words.data(), uint32_t(words.size() / 4));
    d.c[4][0] = 1;
    std::vector<float> v;
    for (int n = 0; n < 2; n++) {
        const float vertex[8] = { float(n), 0, 0, 1, 2, 0, 0, 0 };   // x in [0, 1]; v3.x 2 everywhere
        v.insert(v.end(), vertex, vertex + 8);
    }
    d.bounds = bounds_of(v, 1 | 8);
    d.draw.program = &program;
    CHECK(judge_draw(d.draw) == CullVerdict::kRight);   // x + 2 is in [2, 3]
    v[4 + 8] = 2.5f;   // v3.x now changes
    d.bounds = bounds_of(v, 1 | 8);
    CHECK(judge_draw(d.draw) == CullVerdict::kOtherInput);
    // the registers no attribute supplies come from the device's
    d.bounds = bounds_of(corners_of(0, 1, 0, 0, 0, 0), 1);
    d.vertex_data[3][0] = 2;
    CHECK(judge_draw(d.draw) == CullVerdict::kRight);
}

TEST_CASE("the mode says what happens to a draw proven outside") {
    Draw d;
    CullDraw straddling = d.draw;
    GeometryBounds in = box(-0.5f, 0.5f, -0.5f, 0.5f);
    straddling.bounds = &in;
    ViewCull cull;
    CHECK(cull.mode == CullMode::kOff);
    for (CullMode mode : { CullMode::kOff, CullMode::kCount, CullMode::kOn, CullMode::kCheck }) {
        CAPTURE(cull_mode_name(mode));
        cull.mode = mode;
        const CullAction outside = cull.kept_draw(d.draw);
        CHECK(outside == (mode == CullMode::kOn      ? CullAction::kLeaveOut
                          : mode == CullMode::kCheck ? CullAction::kDrawMarked
                                                     : CullAction::kDraw));
        CHECK(cull.kept_draw(straddling) == CullAction::kDraw);
    }
}

TEST_CASE("the line of a second says, a frame, what was tried, what was outside and why the rest was not") {
    Draw d;
    ViewCull cull;
    cull.mode = CullMode::kCount;
    char line[800];
    CHECK_FALSE(cull.end_frame(1000000, line, sizeof line));   // the first frame starts the clock
    for (int frame = 0; frame < 2; frame++) {
        cull.kept_draw(d.draw);
        CullDraw no_program = d.draw;
        no_program.program = nullptr;
        cull.kept_draw(no_program);
        cull.add_time(2);
        if (!frame) CHECK_FALSE(cull.end_frame(1500000, line, sizeof line));
    }
    REQUIRE(cull.end_frame(2100000, line, sizeof line));
    const std::string text = line;
    CHECK(text.find("device: cull count: 2 frames") != std::string::npos);
    CHECK(text.find("tried 2.0") != std::string::npos);
    CHECK(text.find("right 1.0/36") != std::string::npos);
    CHECK(text.find("no program 1.0") != std::string::npos);
    CHECK(text.find("2.00 us") != std::string::npos);
    // the counts start again
    CHECK_FALSE(cull.end_frame(2200000, line, sizeof line));
    cull.mode = CullMode::kOff;
    cull.kept_draw(d.draw);
    REQUIRE(cull.end_frame(4000000, line, sizeof line));
    CHECK(std::string(line).find("tried 0.0") != std::string::npos);
}

TEST_CASE("the mode's words") {
    CullMode mode = CullMode::kCount;
    CHECK(parse_cull_mode("on", mode));
    CHECK(mode == CullMode::kOn);
    CHECK(parse_cull_mode("off", mode));
    CHECK(mode == CullMode::kOff);
    CHECK(parse_cull_mode("check", mode));
    CHECK(mode == CullMode::kCheck);
    CHECK(parse_cull_mode("count", mode));
    CHECK(mode == CullMode::kCount);
    CHECK_FALSE(parse_cull_mode("1", mode));
    CHECK_FALSE(parse_cull_mode("", mode));
    CHECK(mode == CullMode::kCount);
}

TEST_CASE("the mode is the option --cull, off until it is named") {
    Options options;
    CHECK(options.cull == CullMode::kOff);
    CHECK(apply_option(options, "--cull", "on"));
    CHECK(options.cull == CullMode::kOn);
    CHECK_FALSE(apply_option(options, "--cull", "yes"));
    CHECK(options.cull == CullMode::kOn);
}

// ---- the property: what the test calls outside is outside in the GPU's own arithmetic --------------------------

namespace {

struct Clip {
    float x, y, w;
};

// The program's run (the screen-space end included), then host/shaders.cpp ProgramVertexSource's epilogue, in floats.
Clip gpu_clip(const PositionProgram & program, const float v[16][4], const float c[192][4], const ScreenMap & map) {
    float pos[4];
    program.run(v, c, pos);
    float w = pos[3];
    if (w == 0) w = 1;
    if (fabsf(w) < 1e-10f) w = 1e-10f;
    const float ndc_x = pos[0] * map.screen[0] - 1 + map.half_pixel[0];
    const float ndc_y = 1 - pos[1] * map.screen[1] - map.half_pixel[1];
    return { (ndc_x * map.screen[2] + map.screen[3]) * w, ndc_y * w, w };
}

bool outside(const Clip & p, CullVerdict verdict) {
    switch (verdict) {
    case CullVerdict::kRight: return p.w > 0 && p.x > p.w;
    case CullVerdict::kLeft: return p.w > 0 && p.x < -p.w;
    case CullVerdict::kTop: return p.w > 0 && p.y > p.w;
    case CullVerdict::kBottom: return p.w > 0 && p.y < -p.w;
    case CullVerdict::kBehind: return p.w < 0;
    default: return true;
    }
}

float uniform(Random & random, float low, float high) {
    return low + (high - low) * float(below(random, 1 << 20)) / float(1 << 20);
}

}  // namespace

TEST_CASE("wherever the box test says outside, every point of the box is outside in the float path") {
    Random random(20261224);
    int counts[int(CullVerdict::kCount)] = {};
    for (int trial = 0; trial < 20000; trial++) {
        CAPTURE(trial);
        Draw d;
        // a camera looking down z at a turned and moved model, in the pixels of a viewport of the title's
        const float yaw = uniform(random, -3.14f, 3.14f), pitch = uniform(random, -1.5f, 1.5f);
        const float cy = cosf(yaw), sy = sinf(yaw), cp = cosf(pitch), sp = sinf(pitch);
        const float turn[3][3] = { { cy, 0, sy }, { sy * sp, cp, -cy * sp }, { -sy * cp, sp, cy * cp } };
        const float scale = uniform(random, 0.01f, 30);
        const float t[3] = { uniform(random, -60, 60), uniform(random, -60, 60), uniform(random, -30, 90) };
        const float fx = uniform(random, 0.5f, 3), fy = uniform(random, 0.5f, 3);
        for (int j = 0; j < 3; j++) {
            d.c[0][j] = fx * turn[0][j] * scale;
            d.c[1][j] = fy * turn[1][j] * scale;
            d.c[2][j] = turn[2][j] * scale;
            d.c[3][j] = turn[2][j] * scale;
        }
        d.c[0][3] = fx * t[0];
        d.c[1][3] = fy * t[1];
        d.c[2][3] = t[2];
        d.c[3][3] = t[2];
        ScreenMap map = {};
        const float width = one_in(random, 2) ? 640.0f : 960.0f, height = one_in(random, 2) ? 480.0f : 544.0f;
        map.screen[0] = 2 / width;
        map.screen[1] = 2 / height;
        map.screen[2] = one_in(random, 3) ? 0.75f : 1.0f;
        map.screen[3] = one_in(random, 4) ? uniform(random, -0.25f, 0.25f) : 0;
        map.half_pixel[0] = 1 / (width * 1.5f);
        map.half_pixel[1] = 1 / (height * 1.5f);
        const bool whole = one_in(random, 3);
        const float vx = whole ? 0 : float(below(random, 200)), vy = whole ? 0 : float(below(random, 100));
        const float vw = whole ? width : float(32 + below(random, 400)), vh = whole ? height : float(32 + below(random, 300));
        const float row58[4] = { vw * 0.5f, vh * -0.5f, 1, 0 };
        const float row59[4] = { vx + vw * 0.5f, vy + vh * 0.5f, 0, 0 };
        memcpy(map.row58, row58, 16);
        memcpy(map.row59, row59, 16);
        memcpy(d.c[58], row58, 16);
        memcpy(d.c[59], row59, 16);
        d.draw.map = map;

        const float centre[3] = { uniform(random, -20, 20), uniform(random, -20, 20), uniform(random, -20, 20) };
        const float half = one_in(random, 2) ? uniform(random, 0.01f, 1) : uniform(random, 1, 30);
        float lo[3], hi[3];
        for (int j = 0; j < 3; j++) {
            lo[j] = centre[j] - half * uniform(random, 0, 1);
            hi[j] = centre[j] + half * uniform(random, 0, 1);
        }
        d.bounds = box(lo[0], hi[0], lo[1], hi[1], lo[2], hi[2]);
        const CullVerdict verdict = judge_draw(d.draw);
        counts[int(verdict)]++;
        if (!is_outside(verdict)) continue;
        int wrong = 0;
        for (int point = 0; point < 40; point++) {
            float v[16][4] = {};
            for (int j = 0; j < 3; j++) {
                const float a = point < 8 ? float(point >> j & 1) : uniform(random, 0, 1);
                v[0][j] = point < 8 ? (a ? hi[j] : lo[j]) : lo[j] + (hi[j] - lo[j]) * a;
            }
            v[0][3] = 1;
            if (!outside(gpu_clip(d.program, v, d.c, map), verdict)) wrong++;
        }
        CHECK(wrong == 0);
    }
    MESSAGE("kept " << counts[0] << " left " << counts[1] << " right " << counts[2] << " top " << counts[3]
                    << " bottom " << counts[4] << " behind " << counts[5] << " crossing " << counts[6]);
    // every answer comes up
    for (int v = int(CullVerdict::kKept); v <= int(CullVerdict::kCrossing); v++) CHECK(counts[v] > 300);
}
