// The stage's visibility class (game/src/stage/visibility.cpp): which block holds a point, the mask of the blocks it
// makes visible, and the test of one bit. Checked on hand-built blocks: a block holds a point only when the point is
// inside its own volume and inside one of its parts' volumes; the hint is tried first; the mask is cleared first and
// only the first holding block's links are set.
#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>

#include "stage/stage.h"
#include "stage_fixture.h"

namespace st = game::stage;
using game::Vector3;

namespace {

constexpr xmem::GuestAddr kVisibility = test_support::StageFixture::kObjects;
constexpr xmem::GuestAddr kStageHeader = kVisibility + 0x100;
constexpr xmem::GuestAddr kBlocks = kVisibility + 0x1000;
constexpr xmem::GuestAddr kParts = kVisibility + 0x10000;     // volumes of the parts, 0x90 bytes each
constexpr xmem::GuestAddr kLinks = kVisibility + 0x20000;

// An axis-aligned box as the six planes of a volume: a point on each face and the outward normal. A point is inside
// when (face point - point) . normal >= 0 for all six.
void write_box(game::draw::Volume& v, Vector3 low, Vector3 high) {
    const Vector3 points[6] = {{high.x, 0, 0}, {low.x, 0, 0}, {0, high.y, 0}, {0, low.y, 0}, {0, 0, high.z}, {0, 0, low.z}};
    const Vector3 normals[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    for (int i = 0; i < 6; ++i) {
        v.points[i] = points[i];
        v.normals[i] = normals[i];
    }
}

struct VisibilityFixture : test_support::StageFixture {
    st::Visibility* visibility() { return xmem::host<st::Visibility>(kVisibility); }
    st::StageBlock* block(uint32_t n) { return xmem::host<st::StageBlock>(kBlocks + n * sizeof(st::StageBlock)); }
    game::draw::Volume* part(uint32_t n) { return xmem::host<game::draw::Volume>(kParts + n * sizeof(game::draw::Volume)); }

    VisibilityFixture() {
        at<uint32_t>(kVisibility + 4) = kStageHeader;
        at<uint32_t>(kStageHeader + 4) = kBlocks;
    }
    void set_block_count(int32_t n) { at<int32_t>(kStageHeader + 8) = n; }
    // Block n: its own box, and `part_count` parts starting at part `first_part`.
    void set_block(uint32_t n, Vector3 low, Vector3 high, uint32_t first_part, uint32_t part_count) {
        write_box(block(n)->volume, low, high);
        block(n)->parts = kParts + first_part * sizeof(game::draw::Volume);
        block(n)->part_count = part_count;
    }
};

}  // namespace

TEST_CASE("stage visibility: a block holds a point only inside its own volume and one of its parts' volumes") {
    VisibilityFixture f;
    f.set_block_count(3);
    // Block 0: a big box, one part that holds the point's corner of it. Block 1: the same big box, whose part is elsewhere.
    // Block 2: the big box with no parts at all.
    f.set_block(0, {-10, -10, -10}, {10, 10, 10}, 0, 1);
    write_box(*f.part(0), {0, 0, 0}, {5, 5, 5});
    f.set_block(1, {-10, -10, -10}, {10, 10, 10}, 1, 1);
    write_box(*f.part(1), {-5, -5, -5}, {-1, -1, -1});
    f.set_block(2, {-10, -10, -10}, {10, 10, 10}, 2, 0);

    const Vector3 inside_part_0 = {1, 2, 3};
    const Vector3 inside_part_1 = {-2, -2, -2};
    const Vector3 outside_all = {20, 0, 0};
    CHECK(st::find_block_at(f.visibility(), &inside_part_0, -1) == 0);
    CHECK(st::find_block_at(f.visibility(), &inside_part_1, -1) == 1);   // block 0's part does not hold it
    CHECK(st::find_block_at(f.visibility(), &outside_all, -1) == -1);
    const Vector3 in_big_box_only = {8, 8, 8};   // no part holds it: block 2 has none, so nothing does
    CHECK(st::find_block_at(f.visibility(), &in_big_box_only, -1) == -1);
}

TEST_CASE("stage visibility: the hint is tried first, only when it is a block") {
    VisibilityFixture f;
    f.set_block_count(2);
    f.set_block(0, {-10, -10, -10}, {10, 10, 10}, 0, 1);
    write_box(*f.part(0), {-10, -10, -10}, {10, 10, 10});
    f.set_block(1, {-10, -10, -10}, {10, 10, 10}, 1, 1);
    write_box(*f.part(1), {-10, -10, -10}, {10, 10, 10});
    const Vector3 p = {0, 0, 0};
    CHECK(st::find_block_at(f.visibility(), &p, 1) == 1);    // both hold it; the hint wins
    CHECK(st::find_block_at(f.visibility(), &p, 0) == 0);
    CHECK(st::find_block_at(f.visibility(), &p, 2) == 0);    // not a block (JGE): the first that holds it
    CHECK(st::find_block_at(f.visibility(), &p, -5) == 0);   // negative (JL)
    // A hint that does not hold the point falls through to the scan.
    write_box(*f.part(1), {5, 5, 5}, {6, 6, 6});
    CHECK(st::find_block_at(f.visibility(), &p, 1) == 0);
}

TEST_CASE("stage visibility: no stage is -1") {
    VisibilityFixture f;
    f.at<uint32_t>(kVisibility + 4) = 0;
    const Vector3 p = {0, 0, 0};
    CHECK(st::find_block_at(f.visibility(), &p, 0) == -1);
}

TEST_CASE("stage visibility: the update clears the mask, then sets the links of the first block that holds the point") {
    VisibilityFixture f;
    f.set_block_count(3);
    f.set_block(0, {10, 10, 10}, {20, 20, 20}, 0, 1);   // does not hold the point
    write_box(*f.part(0), {10, 10, 10}, {20, 20, 20});
    f.set_block(1, {-10, -10, -10}, {10, 10, 10}, 1, 1);
    write_box(*f.part(1), {-1, -1, -1}, {1, 1, 1});
    f.set_block(2, {-10, -10, -10}, {10, 10, 10}, 2, 1);   // also holds it, but comes second
    write_box(*f.part(2), {-1, -1, -1}, {1, 1, 1});
    const uint32_t links1[3] = {4, 33, 255};
    f.write(kLinks, links1, sizeof links1);
    f.block(1)->links = xmem::GuestPtr<uint32_t>::at(kLinks);
    f.block(1)->link_count = 3;
    const uint32_t links2[1] = {7};
    f.write(kLinks + 0x100, links2, sizeof links2);
    f.block(2)->links = xmem::GuestPtr<uint32_t>::at(kLinks + 0x100);
    f.block(2)->link_count = 1;
    for (uint32_t& word : f.visibility()->mask) word = 0xFFFFFFFFu;   // stale bits

    const Vector3 p = {0, 0, 0};
    st::update_visibility(f.visibility(), &p);
    CHECK(f.visibility()->mask[0] == (1u << 4));
    CHECK(f.visibility()->mask[1] == (1u << 1));
    CHECK(f.visibility()->mask[7] == (1u << 31));
    CHECK(f.visibility()->mask[2] == 0);
}

TEST_CASE("stage visibility: nothing holds the point clears the mask and sets nothing") {
    VisibilityFixture f;
    f.set_block_count(1);
    f.set_block(0, {10, 10, 10}, {20, 20, 20}, 0, 1);
    write_box(*f.part(0), {10, 10, 10}, {20, 20, 20});
    for (uint32_t& word : f.visibility()->mask) word = 0x12345678u;
    const Vector3 p = {0, 0, 0};
    st::update_visibility(f.visibility(), &p);
    for (uint32_t word : f.visibility()->mask) CHECK(word == 0);
    // And with no stage at all the mask is still cleared first.
    f.at<uint32_t>(kVisibility + 4) = 0;
    for (uint32_t& word : f.visibility()->mask) word = 0x12345678u;
    st::update_visibility(f.visibility(), &p);
    for (uint32_t word : f.visibility()->mask) CHECK(word == 0);
}

TEST_CASE("stage visibility: is_block_visible reads one bit, 0 for a negative index") {
    VisibilityFixture f;
    f.visibility()->mask[0] = 0x00000002;
    f.visibility()->mask[1] = 0x80000000;
    f.visibility()->mask[7] = 0x00000001;
    CHECK(st::is_block_visible(f.visibility(), 1) == 1);
    CHECK(st::is_block_visible(f.visibility(), 0) == 0);
    CHECK(st::is_block_visible(f.visibility(), 63) == 1);
    CHECK(st::is_block_visible(f.visibility(), 224) == 1);
    CHECK(st::is_block_visible(f.visibility(), 225) == 0);
    CHECK(st::is_block_visible(f.visibility(), -1) == 0);
    CHECK(st::is_block_visible(f.visibility(), int32_t(0x80000000)) == 0);
}
