// The render chain of spec M22-R7 (game/src/render/vertex_constants.cpp, frustum.cpp, device_state.cpp, keyframes.cpp,
// object_calls.cpp): hand-worked values, with every call the code makes recorded by the fixture's fake service.
#include <doctest/doctest.h>

#include <cmath>
#include <cstring>
#include <vector>

#include "render/render.h"
#include "render_fixture.h"

namespace rn = game::render;
using namespace render_test;

namespace {

constexpr xmem::GuestAddr kSetVsc = 0x001905F0;
constexpr xmem::GuestAddr kContextPointer = 0x002650D8;
constexpr xmem::GuestAddr kContext = 0x00276000;
constexpr xmem::GuestAddr kContextVtable = 0x00276400;
constexpr xmem::GuestAddr kLink = 0x00276800;
constexpr xmem::GuestAddr kWorld = 0x00277000;
constexpr xmem::GuestAddr kStaging = 0x00264C60;

void set_float(Fixture& f, xmem::GuestAddr address, float value) {
    std::memcpy(&f.at<uint32_t>(address), &value, 4);
}
float get_float(Fixture& f, xmem::GuestAddr address) {
    float value;
    std::memcpy(&value, &f.at<uint32_t>(address), 4);
    return value;
}

// The render context with a world matrix whose cell i holds the dword 0x1000 + i.
void install_context(Fixture& f) {
    f.at<uint32_t>(kContextPointer) = kContext;
    f.at<uint32_t>(kContext) = kContextVtable;
    for (uint32_t slot = 0; slot < 0x100; slot += 4) f.at<uint32_t>(kContextVtable + slot) = 0x00C00000 + slot;
    f.at<uint32_t>(kContext + 0x64) = kLink;
    f.at<uint32_t>(kLink) = kWorld;
    for (uint32_t i = 0; i < 16; ++i) f.at<uint32_t>(kWorld + 4 * i) = 0x1000 + i;
}

}  // namespace

TEST_CASE("set_vertex_constants passes a data pointer to D3D with the kind as the count") {
    Fixture f;
    CHECK(rn::set_vertex_constants(0, 5, 0x00278000, 7) == 0);
    REQUIRE(f.calls.size() == 1);
    CHECK(f.calls[0].target == kSetVsc);
    CHECK(f.calls[0].convention == g::Convention::Stdcall);
    CHECK(f.calls[0].args == std::vector<uint32_t>{5, 0x00278000, 7});
}

TEST_CASE("set_vertex_constants kind 0x10 sets the four planes in four registers") {
    Fixture f;
    CHECK(rn::set_vertex_constants(0, 20, 0, 0x10) == 0);
    REQUIRE(f.calls.size() == 4);
    CHECK(f.calls[0].args == std::vector<uint32_t>{20, 0x00264D28, 1});
    CHECK(f.calls[1].args == std::vector<uint32_t>{21, 0x00264D38, 1});
    CHECK(f.calls[2].args == std::vector<uint32_t>{22, 0x00264D08, 1});
    CHECK(f.calls[3].args == std::vector<uint32_t>{23, 0x00264D18, 1});
}

TEST_CASE("set_vertex_constants returns E_INVALIDARG for kinds no branch takes") {
    Fixture f;
    for (uint32_t kind : {0u, 0x08u, 0x11u, 0x90u, 0x110u, 0x300u, 0x7000u, 0x10000u}) {
        CHECK(rn::set_vertex_constants(0, 1, 0, kind) == 0x80070057u);
    }
    CHECK(f.calls.empty());
}

TEST_CASE("set_vertex_constants kinds 3-7 fetch a matrix from the context, then set four registers") {
    Fixture f;
    install_context(f);
    const uint32_t which[] = {1, 6, 7, 8, 9};
    for (uint32_t kind = 3; kind <= 7; ++kind) {
        f.calls.clear();
        CHECK(rn::set_vertex_constants(0, 10, 0, kind) == 0);
        REQUIRE(f.calls.size() == 2);
        CHECK(f.calls[0].target == 0x00C00000 + 0x68);
        CHECK(f.calls[0].args == std::vector<uint32_t>{kContext, which[kind - 3], kStaging, 1});
        CHECK(f.calls[1].args == std::vector<uint32_t>{10, kStaging, 4});
    }
}

TEST_CASE("set_vertex_constants kind 1 fetches with flag 0 and composes the clip rows") {
    Fixture f;
    install_context(f);
    // The first matrix (the staging) has diagonal cells 0, 5, 10, 11 = 2, 3, 5, 7 and translation 12-14 = 1, 10, 100.
    f.on_call = [&](const Made&) {
        for (uint32_t i = 0; i < 16; ++i) set_float(f, kStaging + 4 * i, 0.0f);
        set_float(f, kStaging + 0, 2.0f);
        set_float(f, kStaging + 4 * 5, 3.0f);
        set_float(f, kStaging + 4 * 10, 5.0f);
        set_float(f, kStaging + 4 * 11, 7.0f);
        set_float(f, kStaging + 4 * 12, 1.0f);
        set_float(f, kStaging + 4 * 13, 10.0f);
        set_float(f, kStaging + 4 * 14, 100.0f);
    };
    // The world matrix's cell i is i + 1 as a float.
    for (uint32_t i = 0; i < 16; ++i) set_float(f, kWorld + 4 * i, float(i + 1));
    CHECK(rn::set_vertex_constants(0, 30, 0, 1) == 0);
    REQUIRE(f.calls.size() == 2);
    CHECK(f.calls[0].args == std::vector<uint32_t>{kContext, 1, kStaging, 0});
    CHECK(f.calls[1].args == std::vector<uint32_t>{30, 0x00264C20, 4});
    // result[4 * r + c] = world[4 * c + min(r, 2)] * diagonal[r] (+ translation[r] for c == 3, r < 3).
    CHECK(get_float(f, 0x00264C20) == 1.0f * 2.0f);               // r 0, c 0: world[0]
    CHECK(get_float(f, 0x00264C24) == 5.0f * 2.0f);               // r 0, c 1: world[4]
    CHECK(get_float(f, 0x00264C2C) == 13.0f * 2.0f + 1.0f);       // r 0, c 3: world[12] + translation 12
    CHECK(get_float(f, 0x00264C30) == 2.0f * 3.0f);               // r 1, c 0: world[1] * 3
    CHECK(get_float(f, 0x00264C3C) == 14.0f * 3.0f + 10.0f);      // r 1, c 3
    CHECK(get_float(f, 0x00264C40) == 3.0f * 5.0f);               // r 2, c 0: world[2] * 5
    CHECK(get_float(f, 0x00264C4C) == 15.0f * 5.0f + 100.0f);     // r 2, c 3
    CHECK(get_float(f, 0x00264C50) == 3.0f * 7.0f);               // r 3, c 0: world[2] * 7
    CHECK(get_float(f, 0x00264C5C) == 15.0f * 7.0f);              // r 3, c 3: no translation
}

TEST_CASE("set_vertex_constants kind 2 stages the transposed world matrix") {
    Fixture f;
    install_context(f);
    CHECK(rn::set_vertex_constants(0, 4, 0, 2) == 0);
    REQUIRE(f.calls.size() == 1);
    CHECK(f.calls[0].args == std::vector<uint32_t>{4, kStaging, 4});
    CHECK(f.at<uint32_t>(kStaging + 0) == 0x1000u);             // cell 0 stays
    CHECK(f.at<uint32_t>(kStaging + 4) == 0x1004u);             // cell 1 is the world matrix's cell 4
    CHECK(f.at<uint32_t>(kStaging + 4 * 14) == 0x100Bu);        // cell 14 is cell 11
}

TEST_CASE("set_vertex_constants kinds 0x1000-0x3000 copy a column of the world matrix as dwords") {
    Fixture f;
    install_context(f);
    CHECK(rn::set_vertex_constants(0, 8, 0, 0x2000) == 0);
    REQUIRE(f.calls.size() == 1);
    CHECK(f.calls[0].args == std::vector<uint32_t>{8, kStaging, 1});
    CHECK(f.at<uint32_t>(kStaging + 0) == 0x1001u);
    CHECK(f.at<uint32_t>(kStaging + 4) == 0x1005u);
    CHECK(f.at<uint32_t>(kStaging + 8) == 0x1009u);
    CHECK(f.at<uint32_t>(kStaging + 12) == 0x100Du);
}

TEST_CASE("set_vertex_constants kind 0x4000 copies three cells of a column and normalizes them") {
    Fixture f;
    install_context(f);
    // Column 0 = (0, 3, 4): length 5.
    set_float(f, kWorld + 0, 0.0f);
    set_float(f, kWorld + 4 * 4, 3.0f);
    set_float(f, kWorld + 4 * 8, 4.0f);
    f.at<uint32_t>(kStaging + 12) = 0xCAFEF00Du;
    CHECK(rn::set_vertex_constants(0, 9, 0, 0x4000) == 0);
    REQUIRE(f.calls.size() == 1);
    CHECK(f.calls[0].args == std::vector<uint32_t>{9, kStaging, 1});
    CHECK(get_float(f, kStaging) == 0.0f);
    CHECK(std::fabs(get_float(f, kStaging + 4) - 0.6f) < 0.001f);
    CHECK(std::fabs(get_float(f, kStaging + 8) - 0.8f) < 0.001f);
    CHECK(f.at<uint32_t>(kStaging + 12) == 0xCAFEF00Du);   // the fourth dword is not touched
}

TEST_CASE("set_vertex_constants kind 0x50 dots the world matrix rows with a plane and normalizes") {
    Fixture f;
    install_context(f);
    // World rows (cells 0-2, 4-6, 8-10): (1,0,0), (0,1,0), (0,0,1). Plane C = (0, 0, 2): dots 0, 0, 2 -> (0, 0, 1).
    for (uint32_t i = 0; i < 16; ++i) set_float(f, kWorld + 4 * i, 0.0f);
    set_float(f, kWorld + 0, 1.0f);
    set_float(f, kWorld + 4 * 4 + 0, 0.0f);
    set_float(f, kWorld + 4 * 1, 0.0f);
    // The rows are at +0, +0x10 and +0x20 bytes: three vectors of three floats.
    set_float(f, kWorld + 0x10 + 4, 1.0f);
    set_float(f, kWorld + 0x20 + 8, 1.0f);
    set_float(f, 0x00264D08, 0.0f);
    set_float(f, 0x00264D0C, 0.0f);
    set_float(f, 0x00264D10, 2.0f);
    CHECK(rn::set_vertex_constants(0, 12, 0, 0x50) == 0);
    REQUIRE(f.calls.size() == 1);
    CHECK(f.calls[0].args == std::vector<uint32_t>{12, kStaging, 1});
    CHECK(get_float(f, kStaging) == 0.0f);
    CHECK(get_float(f, kStaging + 4) == 0.0f);
    CHECK(std::fabs(get_float(f, kStaging + 8) - 1.0f) < 0.001f);
}

TEST_CASE("set_vertex_constants kind 0x100 sends five registers of the light block, 0x200 builds four") {
    Fixture f;
    constexpr xmem::GuestAddr kBlock = 0x00279000;
    f.at<uint32_t>(0x00264D48) = kBlock;
    CHECK(rn::set_vertex_constants(0, 2, 0, 0x100) == 0);
    REQUIRE(f.calls.size() == 1);
    CHECK(f.calls[0].args == std::vector<uint32_t>{2, kBlock, 5});

    f.calls.clear();
    // 0x200: staging = plane B * (block + 0x10) + (block + 0x30); c70 = block * (0x264CA4); c80 = (block + 0x20) *
    // (0x264CB4); the words c7c, c90-c98 come from the block, c9c is zero.
    for (uint32_t i = 0; i < 3; ++i) {
        set_float(f, 0x00264D38 + 4 * i, 2.0f + float(i));        // plane B: 2, 3, 4
        set_float(f, kBlock + 0x10 + 4 * i, 0.5f);
        set_float(f, kBlock + 0x30 + 4 * i, 1.0f);
        set_float(f, kBlock + 4 * i, 10.0f);
        set_float(f, 0x00264CA4 + 4 * i, 0.25f);
        set_float(f, kBlock + 0x20 + 4 * i, 8.0f);
        set_float(f, 0x00264CB4 + 4 * i, 0.5f);
    }
    f.at<uint32_t>(kBlock + 0xC) = 0xAAAA0001;
    f.at<uint32_t>(kBlock + 0x40) = 0x11;
    f.at<uint32_t>(kBlock + 0x44) = 0x22;
    f.at<uint32_t>(kBlock + 0x48) = 0x33;
    CHECK(rn::set_vertex_constants(0, 40, 0, 0x200) == 0);
    REQUIRE(f.calls.size() == 1);
    CHECK(f.calls[0].args == std::vector<uint32_t>{40, kStaging, 4});
    CHECK(get_float(f, kStaging) == 2.0f);                        // 2 * 0.5 + 1
    CHECK(get_float(f, kStaging + 8) == 3.0f);                    // 4 * 0.5 + 1
    CHECK(get_float(f, 0x00264C70) == 2.5f);                      // 10 * 0.25
    CHECK(f.at<uint32_t>(0x00264C7C) == 0xAAAA0001u);
    CHECK(get_float(f, 0x00264C88) == 4.0f);                      // 8 * 0.5
    CHECK(f.at<uint32_t>(0x00264C90) == 0x11u);
    CHECK(f.at<uint32_t>(0x00264C98) == 0x33u);
    CHECK(f.at<uint32_t>(0x00264C9C) == 0u);
}

TEST_CASE("sphere_in_view rejects spheres outside the depth range and classifies the rest") {
    Fixture f;
    set_float(f, 0x0022E6AC, 1.0f);    // near
    set_float(f, 0x0022E6B0, 100.0f);  // far
    // The side planes: factor 1 against depth 1 everywhere (a 45 degree frustum), the radius factor 1.
    for (xmem::GuestAddr a : {0x00264E78u, 0x00264E7Cu, 0x00264E80u, 0x00264E84u, 0x00264E88u, 0x00264E8Cu,
                              0x00264E90u, 0x00264E94u})
        set_float(f, a, 1.0f);
    set_float(f, 0x00264E84, -1.0f);   // the left and bottom planes face the other way: x + r > -z, y + r > -z
    set_float(f, 0x00264E94, -1.0f);
    constexpr xmem::GuestAddr kSphere = 0x0027A000;
    auto sphere = [&](float x, float y, float z, float r) {
        set_float(f, kSphere, x);
        set_float(f, kSphere + 4, y);
        set_float(f, kSphere + 8, z);
        set_float(f, kSphere + 12, r);
    };
    sphere(0, 0, 10, 1);
    CHECK(rn::sphere_in_view(0, kSphere) == 1);         // inside, nearest depth 9 >= near
    sphere(0, 0, 1.5f, 1);
    CHECK(rn::sphere_in_view(0, kSphere) == 2);         // reaches the near plane (0.5 < 1)
    sphere(0, 0, 0.5f, 0.25f);
    CHECK(rn::sphere_in_view(0, kSphere) == 0);         // farthest 0.75 is not above the near plane
    sphere(0, 0, 200, 1);
    CHECK(rn::sphere_in_view(0, kSphere) == 0);         // nearest 199 is not below the far plane
    sphere(50, 0, 10, 1);
    CHECK(rn::sphere_visibility(xmem::host<float>(kSphere)) == 0);   // x - r > depth: right of the frustum
    sphere(-50, 0, 10, 1);
    CHECK(rn::sphere_visibility(xmem::host<float>(kSphere)) == 0);   // left
    sphere(0, 50, 10, 1);
    CHECK(rn::sphere_visibility(xmem::host<float>(kSphere)) == 0);   // above
    sphere(0, -50, 10, 1);
    CHECK(rn::sphere_visibility(xmem::host<float>(kSphere)) == 0);   // below
    sphere(9, 0, 10, 2);
    CHECK(rn::sphere_visibility(xmem::host<float>(kSphere)) == 1);   // straddles the right edge: x - r = 7 < 10
    // NaN in x takes the "x <= 0" branch and fails its ordered "greater" test.
    sphere(std::nanf(""), 0, 10, 1);
    CHECK(rn::sphere_visibility(xmem::host<float>(kSphere)) == 0);
    CHECK(f.calls.empty());
}

TEST_CASE("set_texture_by_index looks the texture up, treats -1 as none and rejects an index past the count") {
    Fixture f;
    constexpr xmem::GuestAddr kTable = 0x0027B000;
    f.at<uint32_t>(0x00264F68) = kTable;
    f.at<uint32_t>(0x00264F70) = 3;
    f.at<uint32_t>(kTable + 4) = 0xBEEF;
    CHECK(rn::set_texture_by_index(0, 2, 1) == 0);
    REQUIRE(f.calls.size() == 1);
    CHECK(f.calls[0].target == 0x0018DF10);
    CHECK(f.calls[0].args == std::vector<uint32_t>{2, 0xBEEF});
    f.calls.clear();
    CHECK(rn::set_texture_by_index(0, 1, -1) == 0);
    CHECK(f.calls[0].args == std::vector<uint32_t>{1, 0});
    f.calls.clear();
    CHECK(rn::set_texture_by_index(0, 1, 3) == 0x80070057u);
    CHECK(f.calls.empty());
}

TEST_CASE("set_stage_addressing writes the three address modes and the dirty bit of the stage") {
    Fixture f;
    f.at<uint32_t>(0x0019DED8) = 0x100;
    CHECK(rn::set_stage_addressing(0, 2, 0) == 0);
    CHECK(f.at<uint32_t>(0x0019DEE0 + 0x100) == 3u);
    CHECK(f.at<uint32_t>(0x0019DEE4 + 0x100) == 3u);
    CHECK(f.at<uint32_t>(0x0019DEE8 + 0x100) == 3u);
    CHECK(f.at<uint32_t>(0x0019DED8) == (0x100u | 4u));
    CHECK(rn::set_stage_addressing(0, 1, 0x0200 | 2) == 0);   // bits 8-10 are cleared: mode 2
    CHECK(f.at<uint32_t>(0x0019DEE0 + 0x80) == 2u);
    CHECK(rn::set_stage_addressing(0, 3, 1) == 0);
    CHECK(f.at<uint32_t>(0x0019DEE0 + 0x180) == 1u);
    CHECK(rn::set_stage_addressing(0, 0, 3) == 0x80070057u);
    CHECK(f.at<uint32_t>(0x0019DEE0) == 0u);
}

TEST_CASE("get_transform copies the kept view transform for type 1 and transposes on request") {
    Fixture f;
    constexpr xmem::GuestAddr kOut = 0x0027C000;
    for (uint32_t i = 0; i < 16; ++i) f.at<uint32_t>(0x00264EF8 + 4 * i) = 100 + i;
    CHECK(rn::get_transform(0, 1, kOut, 0) == 0);
    CHECK(f.at<uint32_t>(kOut + 4) == 101u);
    CHECK(f.calls.empty());
    CHECK(rn::get_transform(0, 1, kOut, 1) == 0);
    CHECK(f.at<uint32_t>(kOut + 4) == 104u);
    CHECK(rn::get_transform(0, 3, kOut, 0) == 0);
    REQUIRE(f.calls.size() == 1);
    CHECK(f.calls[0].target == 0x0018CD70);
    CHECK(f.calls[0].args == std::vector<uint32_t>{3, kOut});
}

TEST_CASE("set_shader_record stores the record's words and sets the shader; clear_shader_block clears the block flag") {
    Fixture f;
    constexpr xmem::GuestAddr kRecord = 0x0027D000;
    f.at<uint32_t>(0x002650D8) = kContext;
    f.at<uint32_t>(kRecord + 4) = 0x1234;
    f.at<uint32_t>(kRecord + 0xC) = 0x5678;
    CHECK(rn::set_shader_record(kRecord) == 0);
    CHECK(f.at<uint32_t>(kContext + 0x68) == 0x5678u);
    CHECK(f.at<uint32_t>(0x00264C18) == 0x1234u);
    CHECK(f.at<uint32_t>(0x00264C1C) == 0x1234u);
    REQUIRE(f.calls.size() == 1);
    CHECK(f.calls[0].target == 0x00190490);
    CHECK(f.calls[0].args == std::vector<uint32_t>{0x1234});
    rn::clear_shader_block(0);
    CHECK(f.at<uint32_t>(0x00264C18) == 0u);
}

TEST_CASE("the keyframe cursor selects records by index and blends them") {
    Fixture f;
    constexpr xmem::GuestAddr kCursorAddr = 0x0027E000;
    constexpr xmem::GuestAddr kRecords = 0x0027E100;   // 16-byte aligned
    auto* cursor = xmem::host<rn::KeyframeCursor>(kCursorAddr);
    cursor->count = 3;
    cursor->base = kRecords;
    cursor->stride = 0x10;
    rn::select_keyframe(cursor, 1);
    CHECK(cursor->current == kRecords + 0x10);
    CHECK(cursor->next == kRecords + 0x20);
    rn::select_keyframe(cursor, 3);   // not below the count: unchanged
    CHECK(cursor->current == kRecords + 0x10);
    rn::select_keyframe(cursor, -1);  // signed: below the count, 32-bit arithmetic
    CHECK(cursor->current == kRecords - 0x10);

    rn::select_keyframe(cursor, 0);
    const float a[4] = {1, 2, 3, 4}, b[4] = {5, 10, 15, 20};
    std::memcpy(xmem::host<float>(kRecords), a, 16);
    std::memcpy(xmem::host<float>(kRecords + 0x10), b, 16);
    alignas(16) float out[4];
    rn::blend_keyframes(cursor, out, 0.0f);
    CHECK(out[0] == 1.0f);
    rn::blend_keyframes(cursor, out, 1.0f);
    CHECK(out[3] == 20.0f);
    rn::blend_keyframes(cursor, out, 0.5f);
    CHECK(out[0] == 3.0f);    // 1 + (5 - 1) * 0.5
    CHECK(out[1] == 6.0f);
    CHECK(out[2] == 9.0f);
    CHECK(out[3] == 12.0f);
    // -0.0f is not the integer zero the original compares with: it blends, and 1 + 4 * -0 = 1.
    rn::blend_keyframes(cursor, out, -0.0f);
    CHECK(out[0] == 1.0f);

    // The owner wrappers read the cursor from [owner + 0x44].
    constexpr xmem::GuestAddr kOwner = 0x0027E800;
    f.at<uint32_t>(kOwner + 0x44) = kCursorAddr;
    rn::select_keyframe_of(kOwner, 2);
    CHECK(cursor->current == kRecords + 0x20);
    rn::blend_keyframes_of(kOwner, out, 0.0f);
}

TEST_CASE("run_pending_calls dispatches the pending words through the object's slots") {
    Fixture f;
    f.at<uint32_t>(kObject + 0xC) = 0;
    CHECK(rn::run_pending_calls(kObject) == 0x800401F0u);
    CHECK(f.calls.empty());

    f.at<uint32_t>(kObject + 0xC) = 1;
    CHECK(rn::run_pending_calls(kObject) == 0);   // nothing pending
    CHECK(f.calls.empty());

    f.at<uint32_t>(kObject + 0x38) = 1;
    f.at<uint32_t>(kObject + 0x24C) = 0x80000007;
    f.at<uint32_t>(kObject + 0x250) = 0x00000009;      // top bit clear: no call
    f.at<uint32_t>(kObject + 0x284) = 1;
    f.at<uint32_t>(kObject + 0x254) = 0x80000003;
    f.respond = [](const Made& m) { return m.target == kObjectSlots + 0x28 ? 0x55u : m.target == kObjectSlots + 0x5C ? 0x66u : 0u; };
    CHECK(rn::run_pending_calls(kObject) == 0x66u);
    REQUIRE(f.calls.size() == 3);
    CHECK(f.calls[0].target == kObjectSlots + 0x1C);
    CHECK(f.calls[0].args == std::vector<uint32_t>{kObject, kObject + 0x34});
    CHECK(f.calls[1].target == kObjectSlots + 0x28);
    CHECK(f.calls[1].args == std::vector<uint32_t>{kObject, 7});
    CHECK(f.calls[2].target == kObjectSlots + 0x5C);
    CHECK(f.calls[2].args == std::vector<uint32_t>{kObject, 3});

    // Without bit 0 of +0x284 the result is the last of slots 0x28 and 0x2C.
    f.calls.clear();
    f.at<uint32_t>(kObject + 0x284) = 0;
    f.at<uint32_t>(kObject + 0x250) = 0x80000009;
    f.respond = [](const Made& m) { return m.target == kObjectSlots + 0x2C ? 0x77u : 0x11u; };
    CHECK(rn::run_pending_calls(kObject) == 0x77u);
}

TEST_CASE("call_each_member calls slot 0x20 of every non-null member and returns the last result") {
    Fixture f;
    constexpr xmem::GuestAddr kList = 0x0027F000;
    f.at<uint32_t>(kObject + 0xC) = 0;
    CHECK(rn::call_each_member(kObject) == 0x800401F0u);
    f.at<uint32_t>(kObject + 0xC) = 1;
    f.at<uint32_t>(kObject + 0x14) = kList;
    f.at<uint32_t>(kObject + 0x18) = kList;
    CHECK(rn::call_each_member(kObject) == 0);
    f.at<uint32_t>(kObject + 0x18) = kList + 12;
    f.at<uint32_t>(kList) = kOther;
    f.at<uint32_t>(kList + 4) = 0;
    f.at<uint32_t>(kList + 8) = kOther;
    f.respond = [](const Made&) { return 0x42u; };
    CHECK(rn::call_each_member(kObject) == 0x42u);
    REQUIRE(f.calls.size() == 2);
    CHECK(f.calls[0].target == kOtherSlots + 0x20);
    CHECK(f.calls[0].args == std::vector<uint32_t>{kOther});
}

// --- Spec M22-R8 ---

namespace {

struct SinkCall {
    int32_t reg;
    xmem::GuestAddr data;
    uint32_t count;
};
std::vector<SinkCall> g_sink_calls;
void record_sink(int32_t reg, xmem::GuestAddr data, uint32_t count) { g_sink_calls.push_back({reg, data, count}); }

}  // namespace

TEST_CASE("set_vertex_constants calls the host's sink, not the registry, for every constant it sets") {
    Fixture f;
    install_context(f);
    g_sink_calls.clear();
    rn::g_vertex_constant_sink = &record_sink;
    CHECK(rn::set_vertex_constants(0, 5, 0x00278000, 7) == 0);
    CHECK(rn::set_vertex_constants(0, 20, 0, 0x10) == 0);
    CHECK(rn::set_vertex_constants(0, 4, 0, 2) == 0);
    rn::g_vertex_constant_sink = nullptr;
    CHECK(f.calls.empty());
    REQUIRE(g_sink_calls.size() == 6);
    CHECK(g_sink_calls[0].reg == 5);
    CHECK(g_sink_calls[0].data == 0x00278000u);
    CHECK(g_sink_calls[0].count == 7u);
    CHECK(g_sink_calls[4].reg == 23);
    CHECK(g_sink_calls[5].reg == 4);
    CHECK(g_sink_calls[5].data == kStaging);
    CHECK(g_sink_calls[5].count == 4u);
    CHECK(f.at<uint32_t>(kStaging + 4) == 0x1004u);   // kind 2 still staged the transposed matrix
}

TEST_CASE("set_vertex_constants kinds 3-7 call get_transform in C++ when the context's slot +0x68 is 0x001542A0") {
    Fixture f;
    install_context(f);
    f.at<uint32_t>(kContextVtable + 0x68) = rn::kGetTransformEntry;
    for (uint32_t i = 0; i < 16; ++i) f.at<uint32_t>(0x00264EF8 + 4 * i) = 0x2000 + i;   // the kept view transform
    g_sink_calls.clear();
    rn::g_vertex_constant_sink = &record_sink;
    // Kind 3 asks for transform 1 with the transpose flag: the view transform's copy, transposed, into the staging.
    CHECK(rn::set_vertex_constants(0, 10, 0, 3) == 0);
    rn::g_vertex_constant_sink = nullptr;
    CHECK(f.calls.empty());   // no registry call: neither the slot nor the constants
    REQUIRE(g_sink_calls.size() == 1);
    CHECK(g_sink_calls[0].count == 4u);
    for (uint32_t c = 0; c < 4; ++c)
        for (uint32_t r = 0; r < 4; ++r) CHECK(f.at<uint32_t>(kStaging + 4 * (4 * c + r)) == 0x2000u + 4 * r + c);
}
