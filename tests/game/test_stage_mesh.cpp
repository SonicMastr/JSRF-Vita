// The mesh drawing object (game/src/stage/mesh_draw.cpp) and the handle table (game/src/stage/handle_table.cpp): the
// construction, the releases and draws (every call a virtual one, recorded by the fixture), the table built from the
// XBE's entries and the handles resolved through the device wrapper.
#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>
#include <vector>

#include "crt/malloc.h"
#include "draw/draw.h"
#include "matrix_fixture.h"
#include "stage/handle_table.h"
#include "stage/mesh_draw.h"
#include "stage_fixture.h"

namespace st = game::stage;
using test_support::RecordedCall;
using test_support::StageFixture;
using test_support::StageHeapFixture;

namespace {

constexpr xmem::GuestAddr kMesh = StageFixture::kObjects;
constexpr xmem::GuestAddr kDevice = StageFixture::kObjects + 0x800;   // the object the part draws go to
constexpr xmem::GuestAddr kDeviceVtable = StageFixture::kObjects + 0x900;
constexpr xmem::GuestAddr kMeshVtable = StageFixture::kObjects + 0xA00;
constexpr xmem::GuestAddr kParts = StageFixture::kObjects + 0x1000;
constexpr xmem::GuestAddr kMatrixSet = StageFixture::kObjects + 0x400;      // +0x20 holds the matrices' address
constexpr xmem::GuestAddr kMatrices = StageFixture::kObjects + 0x2000;

void setup_vtables(StageFixture& f) {
    for (uint32_t slot = 0; slot < 0x40; slot += 4) {
        f.at<uint32_t>(kDeviceVtable + slot) = 0x00D10000 + slot;
        f.at<uint32_t>(kMeshVtable + slot) = 0x00E10000 + slot;
    }
    f.at<uint32_t>(kDevice) = kDeviceVtable;
    f.at<uint32_t>(kMesh) = kMeshVtable;
    f.at<uint32_t>(kMesh + 4) = kDevice;
}

st::MeshDraw* mesh() {
    return xmem::host<st::MeshDraw>(kMesh);
}

RecordedCall device_call(uint32_t slot, std::vector<uint32_t> args) {
    RecordedCall r;
    r.target = 0x00D10000 + slot;
    r.convention = game::guest::Convention::Stdcall;
    r.args = args;
    return r;
}

}  // namespace

TEST_CASE("stage mesh: the constructor runs the draw object's, then sets the flag, the vtable and four more fields") {
    StageFixture f;
    for (uint32_t i = 0; i < 0x90; i += 4) f.at<uint32_t>(kMesh + i) = 0xCCCCCCCCu;
    st::MeshDraw* m = st::construct_mesh_draw(mesh());
    CHECK(m == mesh());
    // The base: the draw object's own constructor (vtable 0x001CAA8C and the flags 9 before the two changes).
    CHECK(m->flags == (9u | 0x1000u));
    CHECK(m->vtable == st::kMeshDrawVtable);
    CHECK(m->device == 0);                // draw::DrawObject::target
    CHECK(m->dword_0x78 == 0x80000000u);
    uint32_t bits;
    std::memcpy(&bits, &m->height, 4);
    CHECK(bits == 0x43160000u);           // 150.0f
    std::memcpy(&bits, &m->half, 4);
    CHECK(bits == 0x3F000000u);           // 0.5f
    CHECK(m->dword_0x80 == 1);
    CHECK(f.at<uint32_t>(kMesh + 0x84) == 0xCCCCCCCCu);
}

TEST_CASE("stage mesh: release_buffers releases each buffer through the object's slot 0x20, frees it and clears it") {
    StageHeapFixture f;
    for (uint32_t slot = 0; slot < 0x40; slot += 4) f.at<uint32_t>(kMeshVtable + slot) = 0x00E10000 + slot;
    f.at<uint32_t>(kMesh) = kMeshVtable;
    const xmem::GuestAddr first = game::crt::malloc(0x40);
    const xmem::GuestAddr second = game::crt::malloc(0x40);
    mesh()->parts = first;
    mesh()->buffer = second;
    CHECK(st::release_buffers(mesh()) == 0);
    REQUIRE(f.calls.size() == 2);
    CHECK(f.calls[0].target == 0x00E10020);
    CHECK(f.calls[0].convention == game::guest::Convention::Thiscall);
    CHECK(f.calls[0].ecx == kMesh);
    CHECK(f.calls[0].args == std::vector<uint32_t>{first});
    CHECK(f.calls[1].args == std::vector<uint32_t>{second});
    CHECK(mesh()->parts == 0);
    CHECK(mesh()->buffer == 0);
    CHECK(game::crt::malloc(0x40) == first);    // both were freed and joined: the next block starts at the first
    CHECK(game::crt::malloc(0x40) == second);
    // With nothing set, nothing is called.
    f.calls.clear();
    mesh()->parts = 0;
    mesh()->buffer = 0;
    CHECK(st::release_buffers(mesh()) == 0);
    CHECK(f.calls.empty());
}

TEST_CASE("stage mesh: submit_part picks the device slot by flag bit 1 and releases the two extra dwords") {
    StageFixture f;
    setup_vtables(f);
    uint32_t source[0x20] = {};
    source[0] = 0xAAAA;
    source[0x64 / 4] = 0xB64;
    source[0x68 / 4] = 0xB68;
    mesh()->flags = 0;
    st::submit_part(mesh(), source);
    REQUIRE(f.calls.size() == 3);
    CHECK(f.calls[0].target == 0x00D10010);
    CHECK(f.calls[0].args == std::vector<uint32_t>{kDevice, 0xAAAA});
    CHECK(f.calls[1].target == 0x00E10020);
    CHECK(f.calls[1].convention == game::guest::Convention::Thiscall);
    CHECK(f.calls[1].ecx == kMesh);
    CHECK(f.calls[1].args == std::vector<uint32_t>{0xB64});
    CHECK(f.calls[2].args == std::vector<uint32_t>{0xB68});
    f.calls.clear();
    mesh()->flags = 2;
    source[0x64 / 4] = 0;
    source[0x68 / 4] = 0;
    st::submit_part(mesh(), source);
    REQUIRE(f.calls.size() == 1);
    CHECK(f.calls[0].target == 0x00D10014);
    f.calls.clear();
    source[0] = 0;
    st::submit_part(mesh(), source);
    CHECK(f.calls.empty());
}

TEST_CASE("stage mesh: parts with a first dword are drawn under their own matrix; the count is read again") {
    StageFixture f;
    setup_vtables(f);
    mesh()->parts = kParts;
    mesh()->part_count = 3;
    f.at<uint32_t>(kParts + 0 * 0x6C) = 0x1000;
    f.at<uint32_t>(kParts + 1 * 0x6C) = 0;
    f.at<uint32_t>(kParts + 2 * 0x6C) = 0x3000;
    f.at<uint32_t>(kMatrixSet + 0x20) = kMatrices;
    for (uint32_t i = 0; i < 3; ++i) {
        game::matrix::Matrix m = test_support::numbered_matrix(float(i), 0.5f);
        f.write(kMatrices + i * 64, &m, sizeof m);
    }
    const float height = 2.5f;
    std::memcpy(&mesh()->height, &height, 4);
    uint32_t height_bits;
    std::memcpy(&height_bits, &height, 4);
    std::vector<game::matrix::Matrix> seen;
    f.on_call = [&](const RecordedCall&) {
        seen.push_back(f.current_matrix());
        return 0u;
    };
    st::draw_parts_at_height(mesh(), 0, kMatrixSet);
    REQUIRE(f.calls.size() == 2);
    CHECK(f.calls[0].target == 0x00D10014);
    CHECK(f.calls[0].args == std::vector<uint32_t>{kDevice, 0x1000, height_bits});
    CHECK(f.calls[1].args == std::vector<uint32_t>{kDevice, 0x3000, height_bits});
    // The matrices loaded are the first and the third of the set.
    CHECK(test_support::same_bits(seen[0], test_support::numbered_matrix(0.0f, 0.5f)));
    CHECK(test_support::same_bits(seen[1], test_support::numbered_matrix(2.0f, 0.5f)));
    // draw_parts: slot 0x1C and no height.
    f.calls.clear();
    st::draw_parts(mesh(), 0, kMatrixSet);
    REQUIRE(f.calls.size() == 2);
    CHECK(f.calls[0].target == 0x00D1001C);
    CHECK(f.calls[0].args == std::vector<uint32_t>{kDevice, 0x1000});
    CHECK(f.calls[1].args == std::vector<uint32_t>{kDevice, 0x3000});
    // No parts at all: no call and no matrix change.
    f.calls.clear();
    mesh()->part_count = 0;
    st::draw_parts(mesh(), 0, kMatrixSet);
    CHECK(f.calls.empty());
}

namespace {

constexpr xmem::GuestAddr kTable = StageFixture::kObjects + 0x4000;

st::HandleTable* table() {
    return xmem::host<st::HandleTable>(kTable);
}

}  // namespace

TEST_CASE("stage handle table: the block holds the entries' +0x14 dwords, the starts and the run lengths follow") {
    StageHeapFixture f;
    // 95 entries of 0x1C bytes: first dword 0 for entries 0, 3, 7 and 50; +0x14 is 1000 + the index.
    for (uint32_t e = 0; e < st::kEntryCount; ++e) {
        const xmem::GuestAddr entry = st::kEntryTable + e * st::kEntryBytes;
        const bool zero = e == 0 || e == 3 || e == 7 || e == 50;
        f.at<uint32_t>(entry) = zero ? 0 : 0x77;
        f.at<uint32_t>(entry + 0x14) = 1000 + e;
        f.at<uint32_t>(entry + 0x18) = 0xDEAD;
    }
    for (uint32_t i = 0; i < 0x580; i += 4) f.at<uint32_t>(kTable + i) = 0xCCCCCCCCu;
    st::HandleTable* result = st::build_handle_table(table());
    CHECK(result == table());
    CHECK(table()->block_bytes == 0x17C);
    CHECK(table()->block != 0);
    for (uint32_t e = 0; e < st::kEntryCount; ++e) {
        CHECK(f.at<uint32_t>(table()->block + e * 4) == 1000 + e);
        CHECK(f.at<uint32_t>(st::kEntryTable + e * st::kEntryBytes + 0x18) == e);
    }
    CHECK(table()->start_count == 4);
    const std::vector<uint32_t> starts_want = {st::kEntryTable, st::kEntryTable + 3 * 0x1C, st::kEntryTable + 7 * 0x1C,
                                               st::kEntryTable + 50 * 0x1C};
    for (uint32_t i = 0; i < 4; ++i) CHECK(f.at<uint32_t>(table()->starts + i * 4) == starts_want[i]);
    // Runs: entries 0-2 (3), 3-6 (4), 7-49 (43), 50-94 (45).
    const std::vector<uint32_t> lengths_want = {3, 4, 43, 45};
    for (uint32_t i = 0; i < 4; ++i) CHECK(f.at<uint32_t>(table()->run_lengths + i * 4) == lengths_want[i]);
    CHECK(table()->dword_0x08 == 0);
    CHECK(table()->dword_0x0C == 0);
    CHECK(f.at<uint32_t>(kTable + 0x20) == 0xCCCCCCCCu);   // the rest is left alone
}

TEST_CASE("stage handle table: the run lengths start from the second zero entry when the first entry is not zero") {
    StageHeapFixture f;
    for (uint32_t e = 0; e < st::kEntryCount; ++e) {
        const xmem::GuestAddr entry = st::kEntryTable + e * st::kEntryBytes;
        f.at<uint32_t>(entry) = (e == 2 || e == 90) ? 0 : 1;
    }
    st::build_handle_table(table());
    CHECK(table()->start_count == 2);
    CHECK(f.at<uint32_t>(table()->run_lengths) == 2);     // entries 0-1
    CHECK(f.at<uint32_t>(table()->run_lengths + 4) == 88);   // 2-89
    CHECK(f.at<uint32_t>(table()->run_lengths + 8) == 5);    // 90-94, written past the two dwords it allocated
}

TEST_CASE("stage handle table: the handles are resolved through slots 0xDC and 0xE0 with the ids the tables hold") {
    StageFixture f;
    // Every dword of the id tables holds its own address, so that each call shows which entry it read.
    for (xmem::GuestAddr a = 0x0020C390; a < 0x0020C700; a += 4) f.at<uint32_t>(a) = a;
    st::resolve_handles(table());
    constexpr uint32_t W = StageFixture::kWrapperTarget, D = StageFixture::kWrapper;
    REQUIRE(f.calls.size() == 164);
    for (const RecordedCall& c : f.calls) CHECK(c.convention == game::guest::Convention::Stdcall);
    // Round 1, step 2 (the 3rd step: k = 2): the first call of its three.
    const RecordedCall& c = f.calls[2 * 3];
    CHECK(c.target == W + 0xDC);
    CHECK(c.args == std::vector<uint32_t>{D, 0x0020C39C, 0x0020C598 + 8, 1, kTable + 0x3C0 + 8 - 0xE8});
    const RecordedCall& c2 = f.calls[2 * 3 + 1];
    CHECK(c2.args == std::vector<uint32_t>{D, 0x0020C3BC, 0x0020C508 + 8, 1, kTable + 0x3C0 + 8});
    const RecordedCall& c3 = f.calls[2 * 3 + 2];
    CHECK(c3.args == std::vector<uint32_t>{D, 0x0020C3CC, 0x0020C478 + 8, 1, kTable + 0x3C0 + 8 + 0xA0});
    // The four closing calls of round 1 (calls 27-30).
    CHECK(f.calls[27].args == std::vector<uint32_t>{D, 0x0020C39C, 0x0020C468, 1, kTable + 0x450 - 0xE8});
    CHECK(f.calls[28].args == std::vector<uint32_t>{D, 0x0020C3BC, 0x0020C458, 1, kTable + 0x450});
    CHECK(f.calls[29].args == std::vector<uint32_t>{D, 0x0020C3CC, 0x0020C458, 1, kTable + 0x450 + 0xA0});
    CHECK(f.calls[30].args == std::vector<uint32_t>{D, 0x1116, 0x0020C448, 1, kTable + 0x450 + 0xB0});
    // Round 3 (the 4th, o = 3): its first call reads the 3rd table entries and the 28th step's id.
    const RecordedCall& r3 = f.calls[3 * 31];
    CHECK(r3.args == std::vector<uint32_t>{D, 0x0020C39C + 12, 0x0020C598 + 4 * 27, 1, kTable + 0x3C0 + 4 * 27 - 0xE8});
    // Then 18 calls into +0x378, 9 into +0x520, the two fixed ones and eleven of slot 0xE0.
    const RecordedCall& b0 = f.calls[124];
    CHECK(b0.args == std::vector<uint32_t>{D, 0x0020C3AC, 0x0020C400, 1, kTable + 0x378});
    const RecordedCall& b9 = f.calls[124 + 9];
    CHECK(b9.args == std::vector<uint32_t>{D, 0x0020C3B0, 0x0020C400 + 36, 1, kTable + 0x378 + 36});
    CHECK(f.calls[124 + 18].args == std::vector<uint32_t>{D, 0x112, 0x0020C3DC, 1, kTable + 0x520});
    CHECK(f.calls[124 + 27].args == std::vector<uint32_t>{D, 0x1206, 0x00201B00, 1, kTable + 0x544});
    CHECK(f.calls[124 + 28].args == std::vector<uint32_t>{D, 0x112, 0x0020B7E0, 1, kTable + 0x548});
    CHECK(f.calls[124 + 29].target == W + 0xE0);
    CHECK(f.calls[124 + 29].args == std::vector<uint32_t>{D, 0x0020B8F8, 1, kTable + 0x54C});
    CHECK(f.calls[163].args == std::vector<uint32_t>{D, 0x0020C2A8, 1, kTable + 0x574});
}
