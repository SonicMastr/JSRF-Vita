// The small functions of the stage file (game/src/stage/misc.cpp): the float table, the setter, the two colour
// packers, and the scene draw (every call a virtual call of the device, recorded by the fixture's service).
#include <doctest/doctest.h>

#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

#include "matrix_fixture.h"
#include "stage/stage.h"
#include "stage_fixture.h"

namespace st = game::stage;
using test_support::RecordedCall;
using test_support::StageFixture;

TEST_CASE("stage float table: the float at the index, 0.0 from index 94 up") {
    StageFixture f;
    constexpr xmem::GuestAddr kTable = StageFixture::kObjects;
    constexpr xmem::GuestAddr kValues = StageFixture::kObjects + 0x100;
    f.at<uint32_t>(kTable) = kValues;
    for (uint32_t i = 0; i < 0x60; ++i) f.at<float>(kValues + i * 4) = 1.5f + float(i);
    const st::FloatTable* table = xmem::host<st::FloatTable>(kTable);
    CHECK(st::float_table_value(table, 0) == 1.5f);
    CHECK(st::float_table_value(table, 93) == 94.5f);
    CHECK(st::float_table_value(table, 94) == 0.0f);   // 0x5E: JAE
    CHECK(st::float_table_value(table, 0xFFFFFFFFu) == 0.0f);
}

TEST_CASE("stage setter: the dword at +4") {
    StageFixture f;
    constexpr xmem::GuestAddr kObject = StageFixture::kObjects;
    f.at<uint32_t>(kObject) = 0x11111111;
    f.at<uint32_t>(kObject + 4) = 0x22222222;
    f.at<uint32_t>(kObject + 8) = 0x33333333;
    st::set_dword_at_04(xmem::host<uint8_t>(kObject), 0xDEADBEEF);
    CHECK(f.at<uint32_t>(kObject) == 0x11111111);
    CHECK(f.at<uint32_t>(kObject + 4) == 0xDEADBEEF);
    CHECK(f.at<uint32_t>(kObject + 8) == 0x33333333);
}

TEST_CASE("stage colour packers: clamp to [0, 1], times 255 rounded to even, packed first float highest") {
    const float quarter[4] = {1.0f, 0.5f, 0.25f, 0.0f};
    // 255, 127.5 -> 128 (ties to even), 63.75 -> 64, 0.
    CHECK(st::pack_unit_colour4(quarter) == 0xFF804000u);
    CHECK(st::pack_unit_colour3(quarter) == 0xFF8040u);
    const float out_of_range[4] = {2.0f, -1.0f, 0.5f, 1.0f};
    CHECK(st::pack_unit_colour4(out_of_range) == 0xFF0080FFu);
    // The fourth float is not read by the three-float packer.
    const float with_nan[4] = {0.0f, 1.0f, 0.0f, std::numeric_limits<float>::quiet_NaN()};
    CHECK(st::pack_unit_colour3(with_nan) == 0x00FF00u);
}

namespace {

constexpr xmem::GuestAddr kView = StageFixture::kObjects;
constexpr xmem::GuestAddr kDevices = StageFixture::kObjects + 0x2000;   // the table: entries at +0x500
constexpr xmem::GuestAddr kTargetObject = StageFixture::kObjects + 0x3000;
constexpr xmem::GuestAddr kTargetVtable = StageFixture::kObjects + 0x3100;
constexpr xmem::GuestAddr kBufferPointer = StageFixture::kObjects + 0x3200;
constexpr xmem::GuestAddr kMatrices = StageFixture::kObjects + 0x4000;
constexpr xmem::GuestAddr kDevice = StageFixture::kWrapper;   // reused as the device object

struct SceneFixture : StageFixture {
    SceneFixture() {
        at<uint32_t>(st::kDeviceTablePointer) = kDevices;
        at<uint32_t>(kDevices + 0x500 + 3 * 4) = kDevice;   // device_index 3
        at<uint32_t>(kView + 4) = kTargetObject;
        at<uint32_t>(kView + 0x0C) = kBufferPointer;
        at<uint32_t>(kBufferPointer) = 0xB0FFE4;
        at<uint32_t>(kView + 0x18) = 3;
        at<uint32_t>(kView + 0x74) = 0x40490FDB;   // bit patterns copied as dwords
        at<uint32_t>(kView + 0x7C) = 0x3F800000;
        at<uint32_t>(kTargetObject) = kTargetVtable;
        at<uint32_t>(kTargetVtable + 0x40) = 0x00F00040;
        for (uint32_t i = 0; i < 3; ++i) {
            game::matrix::Matrix m = test_support::numbered_matrix(1.0f + float(i), 0.5f);
            write(kMatrices + i * 64, &m, sizeof m);
        }
        at<uint32_t>(0x00251D40) = 41;
    }
    st::StageView* view() { return xmem::host<st::StageView>(kView); }
};

}  // namespace

TEST_CASE("stage scene: begin, four state calls, each matrix as transform 0x0B + 4n, the target, the counter, end") {
    SceneFixture f;
    f.at<uint32_t>(kView + 0x1C) = 2;
    std::vector<uint32_t> vector_seen;
    std::vector<game::matrix::Matrix> matrices_seen;
    f.on_call = [&](const RecordedCall& c) -> uint32_t {
        if (c.target == StageFixture::kWrapperTarget + 0x14 && c.args.size() == 4 && c.args[1] == 1) {
            for (uint32_t i = 0; i < 3; ++i) vector_seen.push_back(f.at<uint32_t>(c.args[2] + i * 4));
        }
        if (c.target == StageFixture::kWrapperTarget + 0x14 && c.args[3] == 2) matrices_seen.push_back(f.current_matrix());
        if (c.target == StageFixture::kWrapperTarget + 0x10) return 0x1234;
        return 0;
    };
    const game::matrix::Matrix before = f.current_matrix();
    const uint32_t result = st::draw_view_scene(f.view(), 0x99, kMatrices);
    CHECK(result == 0x1234);   // the end call's EAX
    constexpr uint32_t W = StageFixture::kWrapperTarget;
    REQUIRE(f.calls.size() == 9);
    CHECK(f.calls[0].target == W + 0x0C);
    CHECK(f.calls[0].args == std::vector<uint32_t>{kDevice});
    CHECK(f.calls[1].target == W + 0x14);
    CHECK(f.calls[1].args == std::vector<uint32_t>{kDevice, 0, 0x0020C628, 1});
    CHECK(f.calls[2].args[1] == 1);
    CHECK(f.calls[2].args[3] == 1);
    CHECK(vector_seen == std::vector<uint32_t>{0x40490FDB, 0, 0x3F800000});
    CHECK(f.calls[3].args == std::vector<uint32_t>{kDevice, 6, 0, 0x30});
    CHECK(f.calls[4].args == std::vector<uint32_t>{kDevice, 7, 0, 3});
    CHECK(f.calls[5].args == std::vector<uint32_t>{kDevice, 0x0B, 0, 2});
    CHECK(f.calls[6].args == std::vector<uint32_t>{kDevice, 0x0F, 0, 2});
    CHECK(f.calls[7].target == 0x00F00040);
    CHECK(f.calls[7].args == std::vector<uint32_t>{kTargetObject, 0xB0FFE4});
    CHECK(f.calls[8].target == W + 0x10);
    CHECK(f.calls[8].args == std::vector<uint32_t>{kDevice});
    for (const auto& c : f.calls) CHECK(c.convention == game::guest::Convention::Stdcall);
    REQUIRE(matrices_seen.size() == 2);
    for (uint32_t i = 0; i < 2; ++i) {
        game::matrix::Matrix want = test_support::numbered_matrix(1.0f + float(i), 0.5f);
        CHECK(test_support::same_bits(matrices_seen[i], want));
    }
    CHECK(f.at<uint32_t>(0x00251D40) == 42);
    CHECK(test_support::same_bits(f.current_matrix(), before));   // popped
}

TEST_CASE("stage scene: no matrices still pushes and pops, and a failed begin returns its code before anything else") {
    SceneFixture f;
    f.at<uint32_t>(kView + 0x1C) = 0;
    f.on_call = [](const RecordedCall& c) -> uint32_t { return c.target == StageFixture::kWrapperTarget + 0x10 ? 7 : 0; };
    CHECK(st::draw_view_scene(f.view(), 0, kMatrices) == 7);
    CHECK(f.calls.size() == 7);   // begin, four state calls, the target, end

    SceneFixture g;
    g.on_call = [](const RecordedCall& c) -> uint32_t { return c.target == StageFixture::kWrapperTarget + 0x0C ? 0x80004005u : 0; };
    CHECK(st::draw_view_scene(g.view(), 0, kMatrices) == 0x80004005u);
    CHECK(g.calls.size() == 1);
    CHECK(g.at<uint32_t>(0x00251D40) == 41);
}
