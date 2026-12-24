// Which rows of a vertex program's constants a draw can read (gxm/constant_plan.h). The sources are written the way
// Jet2's ProgramVertexSource and FixedVertexSource write them; tests/device_cost/reference/compare_rows.cpp holds the
// same claims against Jet2's own generator and CPU interpreter.
#include <cstring>
#include <limits>
#include <string>
#include <vector>

#include "constant_plan.h"
#include "doctest.h"

using jet2::gxm::AddressColumn;
using jet2::gxm::address_columns;
using jet2::gxm::address_rows;
using jet2::gxm::constant_plan;
using jet2::gxm::ConstantPlan;
using jet2::gxm::kMaxRows;
using jet2::gxm::RowSet;
using jet2::gxm::rows_mode_named;
using jet2::gxm::RowsMode;
using jet2::gxm::write_rows;

namespace {

// The rows of a set, in order.
std::vector<uint32_t> listed(const RowSet& rows) {
    std::vector<uint32_t> found;
    for (uint32_t row = 0; row < kMaxRows; row++)
        if (rows.has(row)) found.push_back(row);
    return found;
}

// One instruction as ProgramBody writes it.
std::string instruction(const std::string& a, const std::string& b, const std::string& c, const std::string& rest) {
    return "\t{\n\t\tfloat4 A = (" + a + "), B = (" + b + "), C = (" + c + ");\n" + rest + "\t}\n";
}

const std::string kNone = "float4(0,0,0,0).xyzw";

// MOV a0.x, `from`: the address load.
std::string load_address(const std::string& from) {
    return instruction(from, kNone, kNone, "\t\tfloat4 M = A;\n\t\ta0 = (int)floor(A.x + 0.001);\n");
}
// dp4 r12.x, v0, c[offset + a0]
std::string palette_read(unsigned offset, char lane = 'x') {
    const std::string l(1, lane);
    return instruction("v0.xyzw", "Constant(" + std::to_string(offset) + " + a0).xyzw", "v0.xyzw",
                       "\t\tfloat4 M = dot(A, B).xxxx;\n\t\tr12." + l + " = M." + l + ";\n");
}

// A game program's source: the header, c[192], the attributes of `mask` and the instructions.
std::string program(uint16_t mask, const std::string& body) {
    std::string s =
        "cbuffer VSC : register(b0) {\n"
        "\tfloat4 screen;       // 2 / target width\n"
        "\tfloat4 screenView;   // x, y, width, height of the guest viewport\n"
        "\tfloat4 depthRange;   // MinZ, MaxZ\n"
        "\tfloat4 reverse;\n"
        "\tfloat4 defaults[16];\n"
        "\tfloat4 c[192];\n"
        "};\n"
        "float4 Constant(int index) { return (index < 0 || index > 191) ? float4(0,0,0,0) : c[index]; }\n"
        "float4 Mul(float4 a, float4 b) { return a * b; }\n"
        "V2P main(VIn i) {\n";
    for (int i = 0; i < 16; i++) {
        const std::string n = std::to_string(i);
        s += (mask >> i & 1) ? "\tfloat4 v" + n + " = i.a" + n + ";\n" : "\tfloat4 v" + n + " = defaults[" + n + "];\n";
    }
    s += "\tfloat4 r2 = float4(0,0,0,0);\n\tfloat4 r12 = float4(0,0,0,0);\n\tint a0 = 0;\n";
    s += body;
    s += "\n\tV2P o;\n\tfloat w = r12.w;\n\tfloat2 ndc = float2(r12.x * screen.x - 1 + depthRange.z, 1);\n"
         "\t// the depth is reverse.x from w\n\tif (reverse.z != 0) {\n\t\tfloat moved = r12.z - depthRange.x;\n"
         "\t} else moved = 0;\n\treturn o;\n}\n";
    return s;
}

// The rows of the header's screen, depthRange and reverse, and of c[].
constexpr uint32_t kScreen = 0, kDepthRange = 2, kReverse = 3, kDefaults = 4, kC = 20;

constexpr uint16_t kSkinned = 1 << 0 | 1 << 2 | 1 << 5;   // v0, v2 and v5: slots 0, 1, 2 of the vertices

// Blend indices v2.x and v2.y scaled by c[96].x, as the title's skinned programs compute them.
std::string skinned_source() {
    return program(kSkinned,
                   instruction("v2.xyzw", "c[96].xxxx", "v2.xyzw", "\t\tfloat4 M = Mul(A, B);\n\t\tr2.xy = M.xy;\n") +
                       load_address("r2.xyzw") + palette_read(107) + palette_read(108, 'y') + palette_read(109, 'z') +
                       load_address("r2.yyyy") + palette_read(107) + palette_read(108, 'y') + palette_read(109, 'z'));
}

// Vertices of float4s, `slot` of each holding `values` in its first components in turn.
std::vector<float> geometry(const std::vector<std::vector<float>>& vertices, uint32_t slots) {
    std::vector<float> data;
    for (const std::vector<float>& vertex : vertices) {
        std::vector<float> one(slots * 4, 0.0f);
        for (size_t i = 0; i < vertex.size(); i++) one[i] = vertex[i];
        data.insert(data.end(), one.begin(), one.end());
    }
    return data;
}

std::vector<uint32_t> narrowed(const ConstantPlan& plan, const std::vector<float>& vertices, uint32_t slots,
                               float scale) {
    const std::vector<AddressColumn> columns = address_columns(
        vertices.data(), slots * 16, static_cast<uint32_t>(vertices.size() / (slots * 4)), plan.columns);
    RowSet rows;
    REQUIRE(address_rows(plan, columns, scale, rows));
    return listed(rows);
}

}  // namespace

TEST_CASE("plan: a program without a relative read claims what it names, unused defaults not") {
    const std::string source = program(
        1 << 0, instruction("v0.xyzw", "c[96].xyzw", "v3.xyzw",
                            "\t\tfloat4 M = dot(A, B).xxxx;\n\t\tr12.x = M.x;\n") +
                    instruction("c[58].xyzw", "c[59].xyzw", kNone, "\t\tfloat4 M = A;\n\t\tr12.y = M.y;\n"));
    const ConstantPlan plan = constant_plan(source, 1 << 0);
    CHECK(plan.known);
    CHECK_FALSE(plan.relative);
    CHECK(plan.rows == 212);
    CHECK(listed(plan.claim) ==
          std::vector<uint32_t>{kScreen, kDepthRange, kReverse, kDefaults + 3, kC + 58, kC + 59, kC + 96});
}

TEST_CASE("plan: the title's scaled blend indices give the offsets, the vertex slot and the scale") {
    const ConstantPlan plan = constant_plan(skinned_source(), kSkinned);
    REQUIRE(plan.known);
    CHECK(plan.relative);
    CHECK(plan.narrow);
    CHECK_FALSE(plan.zero_address);
    CHECK(plan.offsets == std::vector<uint16_t>{107, 108, 109});
    REQUIRE(plan.sources.size() == 2);
    CHECK(plan.sources[0].slot == 1);
    CHECK(plan.sources[0].component == 0);
    CHECK(plan.sources[1].component == 1);
    CHECK(plan.scale_at == (kC + 96) * 16);
    CHECK(plan.columns == (1ull << 4 | 1ull << 5));
    // The whole palette is every row of c[], the fixed rows with it.
    CHECK(plan.claim.count() == 192 + 3);
    CHECK(listed(plan.fixed) == std::vector<uint32_t>{kScreen, kDepthRange, kReverse, kC + 96});
}

TEST_CASE("plan: a0 straight from an attribute, negated or not, is plain") {
    const ConstantPlan plan = constant_plan(program(1 << 0 | 1 << 5, load_address("-v5.zzzz") + palette_read(96)), 33);
    CHECK(plan.narrow);
    REQUIRE(plan.sources.size() == 1);
    CHECK(plan.sources[0].slot == 1);
    CHECK(plan.sources[0].component == 2);
    CHECK(plan.sources[0].negate);
    CHECK_FALSE(plan.sources[0].scaled);
    CHECK(plan.scale_at == ConstantPlan::kNoScale);
}

TEST_CASE("plan: an address that is not plainly a vertex input takes the whole palette") {
    const auto narrow = [](const std::string& body, uint16_t mask) {
        const ConstantPlan plan = constant_plan(program(mask, body), mask);
        REQUIRE(plan.known);
        REQUIRE(plan.relative);
        CHECK(plan.claim.count() >= 192);
        return plan.narrow;
    };
    constexpr uint16_t kMask = 1 << 0 | 1 << 2;
    // from constants
    CHECK_FALSE(narrow(load_address("c[97].xyzw") + palette_read(107), kMask));
    // from two inputs
    CHECK_FALSE(narrow(instruction("v2.xyzw", kNone, "v0.xyzw", "\t\tfloat4 M = A + C;\n\t\tr2.x = M.x;\n") +
                           load_address("r2.xyzw") + palette_read(107),
                       kMask));
    // from an attribute the vertices do not have
    CHECK_FALSE(narrow(load_address("v3.xyzw") + palette_read(107), kMask));
    // from a temporary nothing wrote
    CHECK_FALSE(narrow(load_address("r2.xyzw") + palette_read(107), kMask));
    // from a relative read
    CHECK_FALSE(narrow(load_address("Constant(0 + a0).xyzw") + palette_read(107), kMask));
    // two scale constants
    CHECK_FALSE(narrow(instruction("v2.xyzw", "c[96].xxxx", "v2.xyzw", "\t\tfloat4 M = Mul(A, B);\n\t\tr2.x = M.x;\n") +
                           load_address("r2.xyzw") +
                           instruction("v2.xyzw", "c[97].xxxx", "v2.xyzw",
                                       "\t\tfloat4 M = Mul(A, B);\n\t\tr2.y = M.y;\n") +
                           load_address("r2.yyyy") + palette_read(107),
                       kMask));
}

TEST_CASE("plan: a temporary's value follows the moves, and a later write replaces it") {
    const std::string mov_from_c =
        instruction(kNone, kNone, "v2.wzyx", "\t\tfloat4 L = C;\n\t\tr2.xyzw = L.xyzw;\n");
    const ConstantPlan moved = constant_plan(program(5, mov_from_c + load_address("r2.xyzw") + palette_read(96)), 5);
    REQUIRE(moved.narrow);
    CHECK(moved.sources[0].component == 3);
    const std::string overwritten =
        mov_from_c + instruction("v2.xyzw", kNone, "v2.xyzw", "\t\tfloat4 M = A + C;\n\t\tr2.x = M.x;\n");
    CHECK_FALSE(constant_plan(program(5, overwritten + load_address("r2.xyzw") + palette_read(96)), 5).narrow);
}

TEST_CASE("plan: a relative read before the first address load reads with a0 = 0") {
    const ConstantPlan plan = constant_plan(program(1, palette_read(96) + load_address("v0.xyzw") + palette_read(97)), 1);
    CHECK(plan.narrow);
    CHECK(plan.zero_address);
    CHECK(narrowed(plan, geometry({{5}}, 1), 1, 1.0f) ==
          std::vector<uint32_t>{kScreen, kDepthRange, kReverse, kC + 96, kC + 97, kC + 101, kC + 102});
}

TEST_CASE("plan: the fixed pipeline's members, lights and matrices") {
    const std::string source =
        "cbuffer VSC : register(b0) {\n\tfloat4 screen;\n\tfloat4 screenView;\n\tfloat4 depthRange;\n\tfloat4 reverse;\n"
        "\tfloat4 defaults[16];\n\n\trow_major float4x4 worldViewProjection;\n\trow_major float4x4 worldView;\n"
        "\trow_major float4x4 viewMatrix;\n\trow_major float4x4 textureMatrix[4];\n"
        "\trow_major float4x4 normalMatrix;   // the inverse\n\n"
        "\tfloat4 materialDiffuse, materialAmbient, materialSpecular, materialEmissive;\n"
        "\tfloat4 materialPower; // power, fog start\n\tfloat4 ambient;\n\tstruct Light {\n"
        "\t\tfloat4 diffuse, specular, ambient, position, direction, attenuation;\n\t} lights[8];\n};\n"
        "V2P main(VIn i) {\n\tfloat4 v0 = i.a0;\n\tfloat4 v4 = defaults[4];\n\tfloat4 v10 = defaults[10];\n"
        "\tfloat4 v11 = defaults[11];\n"
        "\tfloat4 clip = mul(float4(v0.xyz, 1), worldViewProjection);\n"
        "\tfloat3 n = mul(v0.xyz, (float3x3)normalMatrix);\n\tfloat4 md = materialDiffuse;\n"
        "\to.t0 = mul(v10, textureMatrix[2]);\n\to.d0 = lights[1].position + lights[7].ambient + ambient;\n"
        "\to.fog = v4.a;\n}\n";
    const ConstantPlan plan = constant_plan(source, 1);
    REQUIRE(plan.known);
    CHECK_FALSE(plan.relative);
    CHECK(plan.rows == 106);
    std::vector<uint32_t> expected{4 + 4, 4 + 10};
    for (uint32_t row : {20, 21, 22, 23}) expected.push_back(row);       // worldViewProjection
    for (uint32_t row : {40, 41, 42, 43}) expected.push_back(row);       // textureMatrix[2]
    for (uint32_t row : {48, 49, 50, 51}) expected.push_back(row);       // normalMatrix
    expected.push_back(52);                                              // materialDiffuse
    expected.push_back(57);                                              // ambient
    expected.push_back(58 + 6 + 3);                                      // lights[1].position
    expected.push_back(58 + 6 * 7 + 2);                                  // lights[7].ambient
    CHECK(listed(plan.claim) == expected);
}

TEST_CASE("plan: anything it does not know is every row of the buffer") {
    const std::string good = program(1, load_address("v0.xyzw") + palette_read(96));
    REQUIRE(constant_plan(good, 1).known);
    CHECK_FALSE(constant_plan("float4 main() : SV_Position { return 0; }", 0).known);
    CHECK_FALSE(constant_plan("", 0).known);
    std::string typed = good;
    typed.replace(typed.find("\tfloat4 reverse;"), 16, "\tfloat3 reverse;");
    CHECK_FALSE(constant_plan(typed, 1).known);
    // a statement the analysis does not read leaves the palette whole
    std::string odd = good;
    odd.replace(odd.find("r12.x = M.x;"), 12, "r12.x = M.x * 2;");
    const ConstantPlan plan = constant_plan(odd, 1);
    CHECK(plan.known);
    CHECK_FALSE(plan.narrow);
    // and a relative read of another form, every row
    std::string other = good;
    other.replace(other.find("Constant(96 + a0)"), 17, "Constant(a0 + 96)");
    CHECK_FALSE(constant_plan(other, 1).known);
}

TEST_CASE("plan: the rows a geometry's blend indices reach, with the scale of the draw") {
    const ConstantPlan plan = constant_plan(skinned_source(), kSkinned);
    REQUIRE(plan.narrow);
    // v2.x and v2.y in thirds of the blend index, and c[96].x = 3: matrices at 0, 3 and 6
    const std::vector<float> vertices = geometry(
        {{0, 0, 0, 1, 0.0f, 1.0f}, {0, 0, 0, 1, 2.0f, 1.0f}, {1, 0, 0, 1, 2.0f, 0.0f}}, 3);
    std::vector<uint32_t> expected{kScreen, kDepthRange, kReverse, kC + 96};
    for (uint32_t first : {107, 110, 113})
        for (uint32_t i = 0; i < 3; i++) expected.push_back(kC + first + i);
    CHECK(narrowed(plan, vertices, 3, 3.0f) == expected);
    // the same mesh with another scale reaches other rows
    CHECK(narrowed(plan, vertices, 3, 6.0f).back() == kC + 109 + 12);
    CHECK(narrowed(plan, vertices, 3, 0.0f) ==
          std::vector<uint32_t>{kScreen, kDepthRange, kReverse, kC + 96, kC + 107, kC + 108, kC + 109});
}

TEST_CASE("plan: an address at an integer's edge claims both sides of it, past the clamp the nearest register") {
    const ConstantPlan plan = constant_plan(program(1, load_address("v0.xyzw") + palette_read(188) + palette_read(2)), 1);
    REQUIRE(plan.narrow);
    // the offsets 2 and 188 clamp the address to -2 .. 3 (tools/jet2shaders/translate.py rule_relative_reads)
    const auto rows = [&](float x) { return narrowed(plan, geometry({{x}}, 1), 1, 1.0f); };
    const std::vector<uint32_t> fixed{kScreen, kDepthRange, kReverse};
    const auto with = [&fixed](std::vector<uint32_t> more) {
        more.insert(more.begin(), fixed.begin(), fixed.end());
        return more;
    };
    CHECK(rows(1.0f) == with({kC + 3, kC + 189}));
    CHECK(rows(0.999f) == with({kC + 2, kC + 3, kC + 188, kC + 189}));
    // past the clamp: the nearest registers (the bank's programs), and the one offset still in range (Jet2's own run)
    CHECK(rows(100.0f) == with({kC + 5, kC + 102, kC + 191}));
    // below: the clamp reads the lowest registers, and an unclamped read of one offset may still be in range
    CHECK(rows(-10.0f) == with({kC + 0, kC + 178, kC + 186}));
    RowSet out;
    const std::vector<AddressColumn> huge =
        address_columns(geometry({{1e30f}}, 1).data(), 16, 1, plan.columns);
    CHECK_FALSE(address_rows(plan, huge, 1.0f, out));
    CHECK_FALSE(address_rows(plan, {}, 1.0f, out));   // no column of this geometry
}

TEST_CASE("plan: a geometry keeps the distinct values of the columns asked for, unless there are too many or a NaN") {
    std::vector<std::vector<float>> vertices;
    for (int i = 0; i < 100; i++) vertices.push_back({static_cast<float>(i), static_cast<float>(i % 3), 1, 1});
    std::vector<float> data = geometry(vertices, 1);
    const std::vector<AddressColumn> columns = address_columns(data.data(), 16, 100, 0b0111 | 1ull << 4);
    REQUIRE(columns.size() == 2);   // x has 100 values, slot 1 is past the stride
    CHECK(columns[0].column == 1);
    CHECK(columns[0].values == std::vector<float>{0, 1, 2});
    CHECK(columns[1].column == 2);
    CHECK(columns[1].values == std::vector<float>{1});
    data[5] = std::numeric_limits<float>::quiet_NaN();
    CHECK(address_columns(data.data(), 16, 100, 0b0010).empty());
}

TEST_CASE("plan: the modes of JET2_GXM_ROWS") {
    CHECK(rows_mode_named(nullptr) == RowsMode::kMesh);
    CHECK(rows_mode_named("") == RowsMode::kMesh);
    CHECK(rows_mode_named("mesh") == RowsMode::kMesh);
    CHECK(rows_mode_named("all") == RowsMode::kAll);
    CHECK(rows_mode_named("check") == RowsMode::kCheck);
    CHECK(rows_mode_named("nonsense") == RowsMode::kMesh);
}

TEST_CASE("plan: write_rows copies exactly the rows of the set, zero past the game's bytes") {
    std::vector<uint32_t> source(64 * 4);
    for (size_t i = 0; i < source.size(); i++) source[i] = static_cast<uint32_t>(i + 1);
    alignas(16) uint32_t slot[64 * 4];
    std::memset(slot, 0xCD, sizeof slot);
    RowSet rows;
    rows.add(0);
    rows.add(2, 3);
    rows.add(30, 5);   // across the word boundary
    rows.add(63);
    const uint32_t written = write_rows(reinterpret_cast<uint8_t*>(slot), source.data(), 33 * 16 + 4, rows);
    CHECK(written == 1 + 3 + 5 + 1);
    for (uint32_t row = 0; row < 64; row++) {
        for (uint32_t lane = 0; lane < 4; lane++) {
            const uint32_t word = slot[row * 4 + lane];
            const uint32_t at = row * 4 + lane;
            if (!rows.has(row)) CHECK(word == 0xCDCDCDCDu);
            else CHECK(word == (at < 33 * 4 + 1 ? at + 1 : 0u));
        }
    }
    // a whole word of rows
    std::memset(slot, 0xCD, sizeof slot);
    CHECK(write_rows(reinterpret_cast<uint8_t*>(slot), source.data(), 64 * 16, RowSet::first(64)) == 64);
    CHECK(std::memcmp(slot, source.data(), sizeof slot) == 0);
}

TEST_CASE("plan: the claim's spans are made with the claim") {
    for (const std::string& source :
         {skinned_source(), program(1, load_address("v0.xyzw") + palette_read(96)),
          program(0, "")}) {
        const ConstantPlan plan = constant_plan(source, 1);
        CHECK(plan.claim_spans.lines == jet2::gxm::row_spans(plan.claim).lines);
        CHECK(plan.claim_spans.count == jet2::gxm::row_spans(plan.claim).count);
        for (uint32_t i = 0; i < plan.claim_spans.count; i++) {
            CHECK(plan.claim_spans.span[i].first == jet2::gxm::row_spans(plan.claim).span[i].first);
            CHECK(plan.claim_spans.span[i].lines == jet2::gxm::row_spans(plan.claim).span[i].lines);
        }
    }
    CHECK(constant_plan(skinned_source(), kSkinned).claim_spans.lines != 0);
}
