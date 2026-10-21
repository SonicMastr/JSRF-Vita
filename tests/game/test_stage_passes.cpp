// The stage's draw passes (game/src/stage/passes.cpp). Every call a pass makes is a virtual one, so the fixture's
// service records them: checked are the calls, their order and arguments, the cached state globals the passes keep
// (a call only when a cached value changes), which items of which visible blocks are drawn, the matrix stack around
// each draw, and the pending list's radix pass.
#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>
#include <vector>

#include "matrix_fixture.h"
#include "stage/stage.h"
#include "stage_fixture.h"

namespace st = game::stage;
using test_support::RecordedCall;
using test_support::StageFixture;

namespace {

constexpr xmem::GuestAddr kDraw = StageFixture::kObjects;           // the StageDraw
constexpr xmem::GuestAddr kList = kDraw + 0x1000;                   // its ItemRunList
constexpr xmem::GuestAddr kRuns = kDraw + 0x1100;                   // the ItemRuns
constexpr xmem::GuestAddr kItems = kDraw + 0x2000;                  // items, 0x50 bytes each
constexpr xmem::GuestAddr kParts = kDraw + 0x6000;                  // parts, 0x14 bytes each
constexpr xmem::GuestAddr kModels = kDraw + 0x7000;                 // model objects, 0x100 bytes each
constexpr xmem::GuestAddr kWrapper = StageFixture::kWrapper;

constexpr xmem::GuestAddr kCache110 = 0x00251D80, kCacheMaterial = 0x001FA1CC, kCache124 = 0x001FA1D0,
                          kCache138 = 0x00251D84, kCache144 = 0x00251D54, kMask = 0x0020C6C8;

struct PassFixture : StageFixture {
    st::StageDraw* draw() { return xmem::host<st::StageDraw>(kDraw); }
    st::StageItem* item(uint32_t n) { return xmem::host<st::StageItem>(kItems + n * sizeof(st::StageItem)); }
    st::StagePart* part(uint32_t n) { return xmem::host<st::StagePart>(kParts + n * sizeof(st::StagePart)); }
    xmem::GuestAddr model(uint32_t n) { return kModels + n * 0x100; }

    PassFixture() {
        at<uint32_t>(kDraw + 0x10) = kList;
        at<uint32_t>(kDraw + 0x14) = kParts;
        at<uint32_t>(kList) = kRuns;
        for (uint32_t m = 0; m < 8; ++m) at<uint32_t>(model(m)) = kModelVtable;
    }
    // Block `block`'s run: `count` items starting at item `first`.
    void set_run(uint32_t block, uint32_t first, uint32_t count) {
        at<uint32_t>(kRuns + block * 8) = kItems + first * sizeof(st::StageItem);
        at<uint32_t>(kRuns + block * 8 + 4) = count;
    }
    void set_block_count(uint32_t n) { at<uint32_t>(kList + 8) = n; }
    void set_item(uint32_t n, uint32_t part_index, uint32_t kind) {
        item(n)->part = part_index;
        item(n)->kind = kind;
    }
    void set_part(uint32_t n, uint32_t material, uint32_t model_index) {
        part(n)->material = material;
        part(n)->model = model_index ? model(model_index) : 0;
    }
    void make_visible(uint32_t block) { at<uint32_t>(kMask + (block >> 5) * 4) |= 1u << (block & 31); }
};

RecordedCall wrapper_call(uint32_t slot, std::vector<uint32_t> args) {
    RecordedCall r;
    r.target = StageFixture::kWrapperTarget + slot;
    r.convention = game::guest::Convention::Stdcall;
    r.args = args;
    return r;
}
RecordedCall model_call(uint32_t model, std::vector<uint32_t> args) {
    RecordedCall r;
    r.target = StageFixture::kModelTarget + 0x14;
    r.convention = game::guest::Convention::Thiscall;
    r.ecx = model;
    r.args = args;
    return r;
}
bool same(const RecordedCall& a, const RecordedCall& b) {
    return a.target == b.target && a.convention == b.convention && a.ecx == b.ecx && a.args == b.args;
}
void expect_calls(const std::vector<RecordedCall>& got, const std::vector<RecordedCall>& want) {
    REQUIRE(got.size() == want.size());
    for (size_t i = 0; i < want.size(); ++i) {
        INFO("call " << i);
        CHECK(same(got[i], want[i]));
    }
}

}  // namespace

TEST_CASE("stage pass 0: the device state, the sky from a rotation-only matrix, then the visible opaque items") {
    PassFixture f;
    // Two blocks, only block 1 visible. Block 1 holds three items: kind 0 with a model, kind 3, kind 0 without a model.
    f.set_block_count(2);
    f.set_run(0, 0, 1);
    f.set_run(1, 1, 3);
    f.set_item(0, 0, 0);                         // in the invisible block
    f.set_item(1, 1, 0);
    f.set_item(2, 1, 3);
    f.set_item(3, 2, 0);
    f.set_part(0, 0x50, 1);
    f.set_part(1, 0x60, 2);
    f.set_part(2, 0x70, 0);
    f.make_visible(1);
    // Two sky models in the current set (set 1): slots 5 + 0 and 5 + 3.
    f.draw()->current_set = 1;
    f.at<uint32_t>(kDraw + st::kSkyDrawables + (5 + 0) * 4) = f.model(3);
    f.at<uint32_t>(kDraw + st::kSkyData + (5 + 0) * 4) = 0x1111;
    f.at<uint32_t>(kDraw + st::kSkyState + (5 + 0) * 4) = 0x2222;
    f.at<uint32_t>(kDraw + st::kSkyDrawables + (5 + 3) * 4) = f.model(4);
    f.at<uint32_t>(kDraw + st::kSkyData + (5 + 3) * 4) = 0x3333;
    f.at<uint32_t>(kDraw + st::kSkyState + (5 + 3) * 4) = 0x4444;
    f.at<uint32_t>(kCache138) = 7;                   // restored after the sky
    // The matrix with a translation, to see it zeroed while the sky draws and back after.
    f.current_matrix() = test_support::numbered_matrix();
    const game::matrix::Matrix before = f.current_matrix();
    std::vector<game::matrix::Matrix> seen;
    f.on_call = [&](const RecordedCall& c) {
        if (c.target == StageFixture::kModelTarget + 0x14) seen.push_back(f.current_matrix());
        return 0u;
    };

    st::draw_pass_0(f.draw());

    expect_calls(f.calls, {
        wrapper_call(0x124, {kWrapper, 1}),
        wrapper_call(0x138, {kWrapper, 0}),
        model_call(f.model(3), {0x1111, 0x2222}),
        model_call(f.model(4), {0x3333, 0x4444}),
        wrapper_call(0x138, {kWrapper, 7}),
        wrapper_call(0x124, {kWrapper, 0}),
        wrapper_call(0x110, {kWrapper, 1}),
        wrapper_call(0x11C, {kWrapper, 0x60}),
        model_call(f.model(2), {0, 0}),
        wrapper_call(0x110, {kWrapper, 0}),
    });
    // The two sky draws saw the matrix with row 3's x, y, z zeroed (w untouched); the item's draw saw it whole. The
    // stack is back as it was.
    REQUIRE(seen.size() == 3);
    for (size_t i = 0; i < 2; ++i) {
        CHECK(seen[i].m[3][0] == 0);
        CHECK(seen[i].m[3][1] == 0);
        CHECK(seen[i].m[3][2] == 0);
        CHECK(seen[i].m[3][3] == before.m[3][3]);
        CHECK(seen[i].m[0][0] == before.m[0][0]);
    }
    CHECK(test_support::same_bits(seen[2], before));
    CHECK(test_support::same_bits(f.current_matrix(), before));
    CHECK(f.at<uint32_t>(kCache138) == 7);
    CHECK(f.at<uint32_t>(kCache124) == 0);
    CHECK(f.at<uint32_t>(kCacheMaterial) == 0x60);
    CHECK(f.at<uint32_t>(kCache110) == 0);
}

TEST_CASE("stage pass 0: cached state that is already right makes no device call") {
    PassFixture f;
    f.set_block_count(0);
    f.at<uint32_t>(kCache124) = 1;
    f.at<uint32_t>(kCache138) = 0;
    f.at<uint32_t>(kCacheMaterial) = 0;
    f.at<uint32_t>(kCache110) = 1;
    st::draw_pass_0(f.draw());
    // 0x124 is set to 0 after the sky; 0x110 stays 1 until the end, when it is cleared.
    expect_calls(f.calls, {wrapper_call(0x124, {kWrapper, 0}), wrapper_call(0x110, {kWrapper, 0})});
}

TEST_CASE("stage pass 0: the material is set only when it changes, and the part is read again after the call") {
    PassFixture f;
    f.set_block_count(1);
    f.set_run(0, 0, 2);
    f.set_item(0, 0, 0);
    f.set_item(1, 1, 0);
    f.set_part(0, 0x50, 1);
    f.set_part(1, 0x50, 2);   // the same material: no second call
    f.make_visible(0);
    f.at<uint32_t>(kCache124) = 1;
    f.at<uint32_t>(kCache110) = 1;
    f.at<uint32_t>(kCacheMaterial) = 0;
    f.on_call = [&](const RecordedCall& c) {
        // The material call replaces part 0's model: the draw must use the new one.
        if (c.target == StageFixture::kWrapperTarget + 0x11C && f.calls.size() <= 3) f.part(0)->model = f.model(5);
        return 0u;
    };
    st::draw_pass_0(f.draw());
    expect_calls(f.calls, {
        wrapper_call(0x124, {kWrapper, 0}),
        wrapper_call(0x11C, {kWrapper, 0x50}),
        model_call(f.model(5), {0, 0}),
        model_call(f.model(2), {0, 0}),
        wrapper_call(0x110, {kWrapper, 0}),
    });
}

TEST_CASE("stage pass 1: the visible items of kind 3, the material reset first") {
    PassFixture f;
    f.set_block_count(3);
    f.set_run(0, 0, 1);
    f.set_run(1, 1, 2);
    f.set_run(2, 3, 1);
    f.set_item(0, 0, 3);   // block 0 is not visible
    f.set_item(1, 1, 3);
    f.set_item(2, 1, 0);   // another kind
    f.set_item(3, 2, 3);   // block 2 is visible
    f.set_part(0, 0x50, 1);
    f.set_part(1, 0x60, 2);
    f.set_part(2, 0x70, 3);
    f.make_visible(1);
    f.make_visible(2);
    f.at<uint32_t>(kCacheMaterial) = 9;
    st::draw_pass_1(f.draw());
    expect_calls(f.calls, {
        wrapper_call(0x11C, {kWrapper, 0}),
        wrapper_call(0x124, {kWrapper, 1}),
        wrapper_call(0x110, {kWrapper, 1}),
        wrapper_call(0x11C, {kWrapper, 0x60}),
        model_call(f.model(2), {0, 0}),
        wrapper_call(0x11C, {kWrapper, 0x70}),
        model_call(f.model(3), {0, 0}),
        wrapper_call(0x110, {kWrapper, 0}),
    });
    // Pass 1 leaves slot 0x124's cache at 1 (it never resets it).
    CHECK(f.at<uint32_t>(kCache124) == 1);
}

TEST_CASE("stage pass 11: kind 2 items, each drawn under its own matrix, no material call for a part with no model") {
    PassFixture f;
    f.set_block_count(1);
    f.set_run(0, 0, 3);
    f.set_item(0, 0, 2);
    f.set_item(1, 1, 2);
    f.set_item(2, 0, 0);
    f.set_part(0, 0x50, 1);
    f.set_part(1, 0x60, 0);
    f.make_visible(0);
    f.item(0)->matrix = test_support::numbered_matrix(1.0f, 1.0f);
    f.item(1)->matrix = test_support::numbered_matrix(2.0f, 0.5f);
    f.current_matrix() = test_support::numbered_matrix(0.5f, 0.25f);
    const game::matrix::Matrix before = f.current_matrix();
    std::vector<game::matrix::Matrix> seen;
    f.on_call = [&](const RecordedCall& c) {
        if (c.target == StageFixture::kModelTarget + 0x14) seen.push_back(f.current_matrix());
        return 0u;
    };
    st::draw_pass_11(f.draw());
    expect_calls(f.calls, {
        wrapper_call(0x144, {kWrapper, 0, 0xFFFFFFFFu}),
        model_call(f.model(1), {0, 0}),
    });
    REQUIRE(seen.size() == 1);
    // The current matrix at the draw is the item's matrix multiplied on the left (0x001BADB0).
    f.current_matrix() = before;
    game::matrix::push();
    game::matrix::multiply_left(&f.item(0)->matrix);
    CHECK(test_support::same_bits(seen[0], f.current_matrix()));
    game::matrix::pop();
    CHECK(test_support::same_bits(f.current_matrix(), before));
    CHECK(f.at<uint32_t>(kCache144) == 0xFFFFFFFFu);
}

TEST_CASE("stage pass 11: slot 0x144 is not called when it is already -1") {
    PassFixture f;
    f.set_block_count(0);
    f.at<uint32_t>(kCache144) = 0xFFFFFFFFu;
    f.at<uint32_t>(kCacheMaterial) = 4;
    st::draw_pass_11(f.draw());
    expect_calls(f.calls, {wrapper_call(0x11C, {kWrapper, 0})});
}

TEST_CASE("stage pass 8: the pending items in list order, the model's +0x5C set from the item") {
    PassFixture f;
    constexpr xmem::GuestAddr kNodes = kDraw + 0x9000;
    for (uint32_t n = 0; n < 3; ++n) {
        f.at<uint32_t>(kNodes + n * 0x20) = kItems + n * sizeof(st::StageItem);   // the node's item
        f.at<uint32_t>(kNodes + n * 0x20 + 0xC) = n < 2 ? kNodes + (n + 1) * 0x20 : 0;
    }
    f.draw()->pending_first = kNodes;
    f.set_item(0, 0, 0);
    f.set_item(1, 1, 0);
    f.set_item(2, 2, 0);
    f.item(0)->dword_0x4C = 0xA0;
    f.item(1)->dword_0x4C = 0xB0;
    f.item(2)->dword_0x4C = 0xC0;
    f.set_part(0, 0x50, 1);
    f.set_part(1, 0x60, 0);   // no model: skipped, no material call
    f.set_part(2, 0x50, 2);   // the same material as the first
    f.at<uint32_t>(kCacheMaterial) = 0;
    f.at<uint32_t>(kCache110) = 1;
    st::draw_pass_8(f.draw());
    expect_calls(f.calls, {
        wrapper_call(0x11C, {kWrapper, 0x50}),
        model_call(f.model(1), {0, 0}),
        model_call(f.model(2), {0, 0}),
        wrapper_call(0x110, {kWrapper, 0}),
    });
    CHECK(f.at<uint32_t>(f.model(1) + 0x5C) == 0xA0);
    CHECK(f.at<uint32_t>(f.model(2) + 0x5C) == 0xC0);
    CHECK(f.at<uint32_t>(f.model(0) + 0x5C) == 0);
}

TEST_CASE("stage pass 8: an empty list still resets the material and the state") {
    PassFixture f;
    f.at<uint32_t>(kCacheMaterial) = 5;
    st::draw_pass_8(f.draw());
    expect_calls(f.calls, {
        wrapper_call(0x11C, {kWrapper, 0}),
        wrapper_call(0x110, {kWrapper, 1}),
        wrapper_call(0x110, {kWrapper, 0}),
    });
}

namespace {

// A pending node: its item, key (+8) and next (+0xC).
struct SortFixture : PassFixture {
    static constexpr xmem::GuestAddr kNodes = kDraw + 0x9000;
    xmem::GuestAddr node(uint32_t n) { return kNodes + n * 0x20; }
    void build(const std::vector<uint32_t>& keys) {
        for (uint32_t n = 0; n < keys.size(); ++n) {
            at<uint32_t>(node(n) + 8) = keys[n];
            at<uint32_t>(node(n) + 0xC) = n + 1 < keys.size() ? node(n + 1) : 0;
        }
        draw()->pending_first = keys.empty() ? 0 : node(0);
        draw()->pending_last_link = keys.empty() ? kDraw + 0x24 : node(uint32_t(keys.size()) - 1) + 0xC;
    }
    std::vector<uint32_t> order() {
        std::vector<uint32_t> out;
        for (xmem::GuestAddr n = draw()->pending_first; n != 0; n = at<uint32_t>(n + 0xC)) out.push_back((n - kNodes) / 0x20);
        return out;
    }
};

}  // namespace

TEST_CASE("stage pending sort: one radix pass leaves the list descending by the byte, stable among equals") {
    SortFixture f;
    // Keys' byte 0: 5, 9, 5, 0, 9, 200. Descending, ties in list order: 5(node 5)... = nodes 5, 1, 4, 0, 2, 3.
    f.build({5, 9, 5, 0, 9, 200});
    st::sort_pending_pass(f.draw(), 0);
    CHECK(f.order() == std::vector<uint32_t>{5, 1, 4, 0, 2, 3});
    // The last link names the last node's next (0 there), and the list is terminated.
    CHECK(f.draw()->pending_last_link == f.node(3) + 0xC);
    CHECK(f.at<uint32_t>(f.node(3) + 0xC) == 0);
}

TEST_CASE("stage pending sort: four passes sort by the whole key, the shift's low five bits counting") {
    SortFixture f;
    f.build({0x01020304, 0x01020404, 0x00020304, 0x01030304, 0x02000000});
    for (uint32_t shift : {0u, 8u, 16u, 24u}) st::sort_pending_pass(f.draw(), shift);
    // Descending by key: 0x02000000, 0x01030304, 0x01020404, 0x01020304, 0x00020304 = nodes 4, 3, 1, 0, 2.
    CHECK(f.order() == std::vector<uint32_t>{4, 3, 1, 0, 2});
    // 40 & 31 == 8: a shift past 31 wraps like SHR CL.
    SortFixture g;
    g.build({0x0100, 0x0200, 0x0000});
    st::sort_pending_pass(g.draw(), 40);
    CHECK(g.order() == std::vector<uint32_t>{1, 0, 2});
}

TEST_CASE("stage pending sort: an empty list stays empty, the buckets are cleared") {
    SortFixture f;
    f.build({});
    f.draw()->bucket_first[3] = 0x1234;
    st::sort_pending_pass(f.draw(), 0);
    CHECK(f.draw()->pending_first == 0);
    CHECK(f.draw()->pending_last_link == kDraw + 0x24);
    CHECK(f.draw()->bucket_first[3] == 0);
    CHECK(f.draw()->bucket_last_link[3] == kDraw + 0x2C + 3 * 4);
}

TEST_CASE("stage sky update: 0x0005E030 is called for each set sky slot of the current set") {
    PassFixture f;
    f.draw()->current_set = 1;
    f.at<uint32_t>(kDraw + st::kSkyData + (5 + 1) * 4) = 0x1111;
    f.at<uint32_t>(kDraw + st::kSkyData + (5 + 4) * 4) = 0x2222;
    f.at<uint32_t>(0x0020C638 + 1 * 4) = 0xAA;
    f.at<uint32_t>(0x0020C638 + 4 * 4) = 0xBB;
    st::update_sky_models(f.draw());
    REQUIRE(f.calls.size() == 2);
    CHECK(f.calls[0].target == st::kUpdateSkyModel);
    CHECK(f.calls[0].convention == game::guest::Convention::Cdecl);
    CHECK(f.calls[0].args == std::vector<uint32_t>{0x1111, kDraw + st::kSkyState + (5 + 1) * 4, 0xAA, 0});
    CHECK(f.calls[1].args == std::vector<uint32_t>{0x2222, kDraw + st::kSkyState + (5 + 4) * 4, 0xBB, 0});
}
