// The position proof (gxm/position_form.h) on small programs of the shape of Jet2's shader sources: which it accepts,
// and that the clip rows it gives are those of the program's own end, evaluated here by hand.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "doctest.h"
#include "position_form.h"

using namespace jet2::gxm;

namespace {

const std::string kHeader =
    "cbuffer VSC : register(b0) {\n"
    "\tfloat4 screen;\n\tfloat4 screenView;\n\tfloat4 depthRange;\n\tfloat4 reverse;\n\tfloat4 defaults[16];\n";

const std::string kFixed =
    kHeader +
    "\trow_major float4x4 worldViewProjection;\n};\n"
    "V2P main(VIn i) {\n"
    "\tfloat4 v0 = i.a0;\n"
    "\tfloat4 v9 = i.a9;\n"
    "\tfloat4 position = float4(v0.xyz, 1);   // blending off\n"
    "\tfloat4 clip = mul(position, worldViewProjection);\n"
    "\tV2P o;\n"
    "\tfloat sx = clip.x * screenView.z * 0.5 + clip.w * (screenView.x + screenView.z * 0.5);\n"
    "\tfloat sy = -clip.y * screenView.w * 0.5 + clip.w * (screenView.y + screenView.w * 0.5);\n"
    "\tfloat cx = sx * screen.x - clip.w;\n"
    "\tfloat cy = clip.w - sy * screen.y;\n"
    "\tfloat z = clip.z;\n"
    "\to.pos = float4(cx * screen.z + screen.w * clip.w, cy, z, clip.w);\n"
    "\treturn o;\n}\n";

// One instruction as Jet2 writes it.
std::string op(const std::string& a, const std::string& b, const std::string& c, const std::string& m,
               const std::string& writes, const std::string& l = "") {
    std::string text = "\t{\n\t\tfloat4 A = " + a + ", B = " + b + ", C = " + c + ";\n";
    if (!m.empty()) text += "\t\tfloat4 M = " + m + ";\n";
    if (!l.empty()) text += "\t\tfloat4 L = " + l + ";\n";
    return text + writes + "\t}\n";
}

std::string dp4(const std::string& input, int c, const std::string& target, char lane) {
    return op("(" + input + ".xyzw)", "(c[" + std::to_string(c) + "].xyzw)", "(" + input + ".xyzw)", "dot(A, B).xxxx",
              std::string("\t\t") + target + "." + lane + " = M." + lane + ";\n");
}

const std::string kViewport =
    op("(r12.xyzw)", "(c[58].xyzw)", "(r12.wwww)", "Mul(A, B)", "\t\tr1.x = L.x;\n\t\tr12.xyz = M.xyz;\n",
       "Rcc(C.x).xxxx");
const std::string kViewportEnd = op("(r12.xyzw)", "(r1.xxxx)", "(c[59].xyzw)", "Mul(A, B) + C",
                                    "\t\tr12.xyz = M.xyz;\n");
const std::string kTail =
    "\tV2P o;\n"
    "\tfloat w = r12.w;\n"
    "\tif (w == 0) w = 1;\n"
    "\tif (abs(w) < 1e-10) w = 1e-10;\n"
    "\tfloat2 ndc = float2(r12.x * screen.x - 1 + depthRange.z, 1 - r12.y * screen.y - depthRange.w);\n"
    "\tfloat zr = (1 - r12.z) * w;\n"
    "\to.pos = float4((ndc.x * screen.z + screen.w) * w, ndc.y * w, zr + reverse.w * w, w);\n"
    "\treturn o;\n}\n";

std::string program(const std::string& body) {
    return kHeader +
           "\tfloat4 c[192];\n};\n"
           "float4 Constant(int i) { return c[i]; }\n"
           "V2P main(VIn i) {\n"
           "\tfloat4 v0 = i.a0;\n\tfloat4 v1 = i.a1;\n\tfloat4 v3 = defaults[3];\n"
           "\tfloat4 r0 = float4(0,0,0,0);\n\tfloat4 r2 = float4(0,0,0,0);\n\tfloat4 r12 = float4(0,0,0,0);\n"
           "\tfloat4 oD0 = float4(1,1,1,1);\n\tint a0 = 0;\n" +
           body + kTail;
}

// world = v0 * c[96..99] (dp4), clip = world * c[100..103], a colour from v1 besides
const std::string kTransform =
    dp4("v0", 96, "r2", 'x') + dp4("v0", 97, "r2", 'y') + dp4("v0", 98, "r2", 'z') + dp4("v0", 99, "r2", 'w') +
    op("(v1.xyzw)", "(v1.xyzw)", "(v1.xyzw)", "A", "\t\toD0.xyzw = M.xyzw;\n") + dp4("r2", 100, "r12", 'x') +
    dp4("r2", 101, "r12", 'y') + dp4("r2", 102, "r12", 'z') + dp4("r2", 103, "r12", 'w') +
    // the colour written again from the position: nothing of r12's
    op("(r12.xyzw)", "(c[104].xyzw)", "(v3.xyzw)", "Mul(A, B) + C", "\t\toD0.xyzw = M.xyzw;\n");

struct Block {
    std::vector<float> floats = std::vector<float>(80 + 4 * 192, 0.0f);
    float* at(uint32_t byte) { return floats.data() + byte / 4; }
    void set(uint32_t byte, float x, float y, float z, float w) {
        const float v[4] = {x, y, z, w};
        std::memcpy(at(byte), v, sizeof v);
    }
    void constant(int c, float x, float y, float z, float w) { set(320 + 16 * static_cast<uint32_t>(c), x, y, z, w); }
    uint32_t bytes() const { return static_cast<uint32_t>(floats.size() * 4); }
};

float dot4(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3]; }

double row_at(const double* row, const float* p) { return row[0] * p[0] + row[1] * p[1] + row[2] * p[2] + row[3]; }

Block screen_block() {
    Block block;
    block.set(0, 1.0f / 320, 1.0f / 240, 1.125f, -0.125f);   // screen
    block.set(16, 4, 8, 640, 480);                           // screenView
    block.set(32, 0, 1, 0.001f, -0.002f);                    // depthRange
    return block;
}

// clip_rows reads the form's rows and nothing else: of a block that holds them alone, NaN everywhere else, it makes
// the same rows of the clip position (the draw records carry only these, run_pass.h).
void check_rows_suffice(const PositionForm& form, Block& block, uint32_t bytes) {
    Block only;
    std::fill(only.floats.begin(), only.floats.end(), std::nanf(""));
    for (const uint16_t offset : form.rows) {
        float row[4] = {};
        if (offset < bytes) std::memcpy(row, block.at(offset), std::min<uint32_t>(bytes - offset, 16));
        std::memcpy(only.at(offset), row, sizeof row);
    }
    ClipRows whole, gathered;
    REQUIRE(clip_rows(form, block.floats.data(), bytes, whole));
    REQUIRE(clip_rows(form, only.floats.data(), only.bytes(), gathered));
    for (int i = 0; i < 4; ++i) {
        CHECK(gathered.x[i] == whole.x[i]);
        CHECK(gathered.y[i] == whole.y[i]);
        CHECK(gathered.w[i] == whole.w[i]);
    }
}

}  // namespace

TEST_CASE("position: the fixed function pipeline's rows are those of its end") {
    const auto form = position_form(kFixed);
    REQUIRE(form != nullptr);
    CHECK(form->kind == PositionForm::Kind::kFixed);
    Block block = screen_block();
    const float matrix[4][4] = {{1.5f, 0.1f, 0.3f, 0.2f}, {0.2f, 2.0f, 0.1f, -0.1f}, {-0.3f, 0.2f, 1.0f, 0.9f},
                                {3.0f, -2.0f, 4.0f, 30.0f}};
    for (int i = 0; i < 4; ++i)
        block.set(320 + 16 * static_cast<uint32_t>(i), matrix[i][0], matrix[i][1], matrix[i][2], matrix[i][3]);
    ClipRows rows;
    REQUIRE(clip_rows(*form, block.floats.data(), block.bytes(), rows));
    CHECK(form->rows.size() == 7);   // screen, depthRange, screenView and the matrix
    check_rows_suffice(*form, block, block.bytes());
    const float* screen = block.at(0);
    const float* view = block.at(16);
    for (int n = 0; n < 50; ++n) {
        const float p[3] = {float(n) - 20, float(n % 7) * 3 - 9, float(n % 5) - 2};
        float clip[4];
        for (int j = 0; j < 4; ++j) clip[j] = p[0] * matrix[0][j] + p[1] * matrix[1][j] + p[2] * matrix[2][j] + matrix[3][j];
        const float sx = clip[0] * view[2] * 0.5f + clip[3] * (view[0] + view[2] * 0.5f);
        const float sy = -clip[1] * view[3] * 0.5f + clip[3] * (view[1] + view[3] * 0.5f);
        const float cx = sx * screen[0] - clip[3];
        const float cy = clip[3] - sy * screen[1];
        CHECK(row_at(rows.x, p) == doctest::Approx(cx * screen[2] + screen[3] * clip[3]).epsilon(1e-4));
        CHECK(row_at(rows.y, p) == doctest::Approx(cy).epsilon(1e-4));
        CHECK(row_at(rows.w, p) == doctest::Approx(clip[3]).epsilon(1e-5));
    }
}

TEST_CASE("position: a program of dot products and the console's viewport step gives its end's rows") {
    const auto form = position_form(program(kTransform + kViewport + kViewportEnd));
    REQUIRE(form != nullptr);
    CHECK(form->kind == PositionForm::Kind::kProgram);
    CHECK(form->steps.size() == 7);   // r2's four, r12's x, y and w
    Block block = screen_block();
    block.constant(96, 1, 0, 0.5f, 3);
    block.constant(97, 0, 2, 0, -1);
    block.constant(98, -0.5f, 0, 1, 2);
    block.constant(99, 0, 0, 0, 1);
    block.constant(100, 1.2f, 0, 0.1f, 0.5f);
    block.constant(101, 0, 1.6f, 0.2f, -0.5f);
    block.constant(102, 0, 0, 1.01f, -1);
    block.constant(103, 0.1f, 0.2f, 0.9f, 20);
    block.constant(58, 320, -240, 16777215, 0);
    block.constant(59, 320.53125f, 240.53125f, 0, 0);
    ClipRows rows;
    REQUIRE(clip_rows(*form, block.floats.data(), block.bytes(), rows));
    CHECK(form->rows.size() == 11);   // screen, depthRange, c[58], c[59], c[96..101] and c[103]; not c[102], z's
    check_rows_suffice(*form, block, block.bytes());
    const float* screen = block.at(0);
    const float* depth = block.at(32);
    for (int n = 0; n < 60; ++n) {
        const float p[4] = {float(n) - 30, float(n % 11) * 2 - 10, float(n % 13) - 40, 1};
        float r2[4], r12[4];
        for (int j = 0; j < 4; ++j) r2[j] = dot4(p, block.at(320 + 16 * (96 + static_cast<uint32_t>(j))));
        for (int j = 0; j < 4; ++j) r12[j] = dot4(r2, block.at(320 + 16 * (100 + static_cast<uint32_t>(j))));
        const float rcc = 1.0f / r12[3];
        const float* scale = block.at(320 + 16 * 58);
        const float* offset = block.at(320 + 16 * 59);
        const float x = r12[0] * scale[0] * rcc + offset[0], y = r12[1] * scale[1] * rcc + offset[1];
        const float w = r12[3];
        const float ndc_x = x * screen[0] - 1 + depth[2], ndc_y = 1 - y * screen[1] - depth[3];
        CHECK(row_at(rows.x, p) == doctest::Approx((ndc_x * screen[2] + screen[3]) * w).epsilon(1e-3));
        CHECK(row_at(rows.y, p) == doctest::Approx(ndc_y * w).epsilon(1e-3));
        CHECK(row_at(rows.w, p) == doctest::Approx(w).epsilon(1e-5));
    }
}

TEST_CASE("position: a constant past the game's block reads zero") {
    const auto form = position_form(program(kTransform + kViewport + kViewportEnd));
    REQUIRE(form != nullptr);
    Block block = screen_block();
    block.constant(99, 0, 0, 0, 1);
    block.constant(103, 0, 0, 0, 5);
    ClipRows rows;
    REQUIRE(clip_rows(*form, block.floats.data(), 320 + 16 * 100, rows));
    CHECK(rows.w[3] == 0);
    check_rows_suffice(*form, block, 320 + 16 * 100);
}

TEST_CASE("position: programs whose position is not linear in the position attribute have no form") {
    const std::string tail = kViewport + kViewportEnd;
    // a palette: relative addressing
    CHECK(position_form(program(op("(v0.xyzw)", "(Constant(107 + a0).xyzw)", "(v0.xyzw)", "dot(A, B).xxxx",
                                   "\t\tr2.x = M.x;\n") +
                                kTransform.substr(dp4("v0", 96, "r2", 'x').size()) + tail)) == nullptr);
    // another attribute in the position
    CHECK(position_form(program(kTransform + op("(r12.xyzw)", "(v1.xyzw)", "(r12.xyzw)", "Mul(A, B) + C",
                                                "\t\tr12.x = M.x;\n") +
                                tail)) == nullptr);
    // a product of two numbers that depend on the vertex
    CHECK(position_form(program(kTransform + op("(r2.xyzw)", "(r2.xyzw)", "(r2.xyzw)", "Mul(A, B)",
                                                "\t\tr12.y = M.y;\n") +
                                tail)) == nullptr);
    // an operation that is not known to be linear
    CHECK(position_form(program(kTransform + op("(r2.xyzw)", "(c[5].xyzw)", "(r2.xyzw)", "Max(A, B)",
                                                "\t\tr12.x = M.x;\n") +
                                tail)) == nullptr);
    // no viewport step, or only half of it
    CHECK(position_form(program(kTransform)) == nullptr);
    CHECK(position_form(program(kTransform + kViewport)) == nullptr);
    // r12 changed after the step
    CHECK(position_form(program(kTransform + tail + op("(r2.xyzw)", "(r2.xyzw)", "(r2.xyzw)", "A",
                                                       "\t\tr12.x = M.x;\n"))) == nullptr);
    // the position read through an attribute the position does not come from
    CHECK(position_form(program(dp4("v1", 100, "r12", 'x') + kTransform.substr(0, 0) + tail)) == nullptr);
    // a fixed function program that blends, or that changes the clip position
    std::string other = kFixed;
    other.replace(other.find("\tV2P o;\n"), 0, "\tclip.x = clip.x + 1;\n");
    CHECK(position_form(other) == nullptr);
    other = kFixed;
    other.replace(other.find("float4(v0.xyz, 1)"), 17, "float4(v0.xyz + v3, 1)");
    CHECK(position_form(other) == nullptr);
    CHECK(position_form("V2P main(VIn i) {\n\to.pos = i.a0;\n}\n") == nullptr);
}

TEST_CASE("position: a dependence that stays out of x, y and w does not matter") {
    // z made of another attribute, and a product into r0 that the position never reads
    const auto form = position_form(program(
        kTransform + op("(v1.xyzw)", "(v1.xyzw)", "(v1.xyzw)", "Mul(A, B)", "\t\tr0.xyzw = M.xyzw;\n") +
        op("(r12.xyzw)", "(r0.xyzw)", "(r12.xyzw)", "Mul(A, B)", "\t\tr12.z = M.z;\n") + kViewport + kViewportEnd));
    REQUIRE(form != nullptr);
    CHECK(form->steps.size() == 7);
}
