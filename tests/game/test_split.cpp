// Spec M25-D1, D2 (game/src/split/split.h): a run of work split in two, the first half on the game thread and the
// second with the split worker's tag, then merged, leaves guest memory byte for byte as the same work run serially.
// Here both halves run on the test's thread, one after the other, as deterministic mode runs them.
#include <doctest/doctest.h>

#include <xmem/thread_tag.h>

#include <cstdint>
#include <cstring>
#include <cstdio>
#include <string>
#include <stdexcept>
#include <vector>

#include "collision/collision.h"
#include "kernel_fake.h"
#include "math/math.h"
#include "matrix_fixture.h"
#include "rng.h"
#include "split/split.h"
#include "task/task.h"

namespace {

namespace mx = game::matrix;
namespace c = game::collision;
using test_support::MatrixFixture;

// The worker's guest memory, in the fixture's spare room: its copy of the module block and its matrix block (the
// scratch matrix, a spare, and 16 cells).
constexpr xmem::GuestAddr kWorkerModule = 0x0026E000;
constexpr xmem::GuestAddr kWorkerBlock = 0x0026E100;
constexpr uint32_t kWorkerCells = 16;
constexpr xmem::GuestAddr kWorkerEnd = kWorkerBlock + (kWorkerCells + 2) * 64;
// A triangle for distance_to_plane (the geometry result dword), and the tasks' collision items: an entry (0x24 bytes)
// and a node (8 bytes) each, 0x40 apart.
constexpr xmem::GuestAddr kPlane = 0x00232300;
constexpr xmem::GuestAddr kItems = 0x00232400;
constexpr uint32_t kTasks = 6;
xmem::GuestAddr entry_of(uint32_t task) {
    return kItems + task * 0x40;
}
xmem::GuestAddr node_of(uint32_t task) {
    return kItems + task * 0x40 + 0x30;
}

// Sets the thread tag for a scope, and back to 0 after.
struct Tagged {
    explicit Tagged(uint32_t tag) { xmem::set_thread_tag(tag); }
    ~Tagged() { xmem::set_thread_tag(0); }
};

// The state a split starts from: the game's stack two cells deep with numbered matrices in every cell (the cells above
// the current one stand for stale ones), the collision world's lists as 0x000161B0 leaves them with one entry already
// on list 4, a plane, and the angle table entries the tasks use.
void set_up(MatrixFixture& f) {
    f.at<uint32_t>(mx::kStackBlock) = MatrixFixture::kBlock;
    f.at<uint32_t>(MatrixFixture::kCell) = MatrixFixture::kFirst + 2 * 64;
    for (uint32_t i = 0; i < 16; ++i)
        f.matrix_at(MatrixFixture::kFirst + i * 64) = test_support::numbered_matrix(1.0f + float(i), 0.25f);
    f.matrix_at(MatrixFixture::kBlock) = test_support::numbered_matrix(-3.0f, 0.5f);   // the scratch matrix
    c::World& world = f.at<c::World>(c::kWorld);
    for (uint32_t i = 0; i < 4; ++i) world.node_list_last_links[i] = c::kWorld + 0x10 + 4 * i;
    f.at<uint32_t>(c::kWorld + 0x2C) = 0x00232000;    // an entry already on the list at +0x2C
    world.first_list_last_link = 0x00232000 + 0x20;
    world.second_list_last_link = c::kWorld + 0x30;
    world.third_list_last_link = c::kWorld + 0x34;
    std::memset(&f.at<uint8_t>(kItems), 0xAA, kTasks * 0x40);
    game::math::Triangle& plane = f.at<game::math::Triangle>(kPlane);
    plane.d = 2.5f;
    plane.normal = game::Vector3{0.0f, 1.0f, 0.0f};
    for (int32_t a = 0; a < 8; ++a) f.set_angle(a * 0x1000, 0.125f * float(a), 1.0f - 0.0625f * float(a));
}

// One task's work, as an update method does it: identity, a translation, `pushes` nested rotations, a length (the
// result dword), the plane distance for task 1 only (the geometry result dword), an axis rotation for task 4 only (the
// scratch matrix and the cosine dword), the pops, and an entry and a node appended to the world's lists.
void run_task(MatrixFixture& f, uint32_t task, uint32_t pushes) {
    mx::load_identity();
    mx::translate(float(task), 2.0f * float(task), 0.5f);
    for (uint32_t p = 0; p < pushes; ++p) {
        mx::push();
        mx::rotate_x(int32_t(p + 1) * 0x1000);
    }
    const game::Vector3 v{float(task), 1.0f, 2.0f};
    game::math::length(&v);
    if (task == 1) game::math::distance_to_plane(nullptr, &v, &f.at<game::math::Triangle>(kPlane));
    if (task == 4) {
        const mx::AxisAngle axis{0.0f, 1.0f, 0.0f, 0x2000};
        mx::rotate_axis(&axis);
    }
    for (uint32_t p = 0; p < pushes; ++p) mx::pop();
    c::World* world = &f.at<c::World>(c::kWorld);
    c::add_entry(world, &f.at<c::Entry>(entry_of(task)));
    c::add_node_to_list_2(world, &f.at<c::Node>(node_of(task)));
}

constexpr xmem::GuestAddr kLow = 0x001C0000, kHigh = 0x00270000;

std::vector<uint8_t> snapshot() {
    std::vector<uint8_t> bytes(kHigh - kLow);
    std::memcpy(bytes.data(), xmem::host<const uint8_t>(kLow), bytes.size());
    std::memset(bytes.data() + (kWorkerModule - kLow), 0, kWorkerEnd - kWorkerModule);   // the worker's own memory
    return bytes;
}

// The serial run's memory, and the split run's (tasks 0-2 on the game thread with `game_pushes`, 3-5 with the worker's
// tag with `worker_pushes`, merged).
std::vector<uint8_t> serial_run(uint32_t game_pushes, uint32_t worker_pushes) {
    MatrixFixture f;
    set_up(f);
    for (uint32_t t = 0; t < kTasks; ++t) run_task(f, t, t < 3 ? game_pushes : worker_pushes);
    return snapshot();
}
std::vector<uint8_t> split_run(uint32_t game_pushes, uint32_t worker_pushes) {
    MatrixFixture f;
    set_up(f);
    REQUIRE(game::split::begin_worker(kWorkerModule, kWorkerBlock, kWorkerCells, c::kWorld));
    for (uint32_t t = 0; t < 3; ++t) run_task(f, t, game_pushes);
    {
        Tagged worker(xmem::kSplitWorkerTag);
        for (uint32_t t = 3; t < kTasks; ++t) run_task(f, t, worker_pushes);
    }
    REQUIRE(game::split::merge_worker());
    return snapshot();
}

// The first differing guest address, for the failure message.
std::string first_difference(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    char text[16] = "none";
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i] == b[i]) continue;
        std::snprintf(text, sizeof text, "0x%08X", unsigned(kLow + i));
        break;
    }
    return text;
}

}  // namespace

TEST_CASE("M25-D1, D2: a split run merged leaves memory as the serial run: the worker shallower than the game half") {
    // The game half reaches cell 5, the worker cell 3: cells 4 and 5 keep the game half's matrices.
    const std::vector<uint8_t> serial = serial_run(3, 1);
    const std::vector<uint8_t> split = split_run(3, 1);
    CHECK_MESSAGE(serial == split, "first difference at ", first_difference(serial, split));
}

TEST_CASE("M25-D1, D2: a split run merged leaves memory as the serial run: the worker deeper than the game half") {
    const std::vector<uint8_t> serial = serial_run(1, 3);
    const std::vector<uint8_t> split = split_run(1, 3);
    CHECK_MESSAGE(serial == split, "first difference at ", first_difference(serial, split));
}

TEST_CASE("M25-D1: on the worker the matrix and math functions reach its own copies until the merge") {
    MatrixFixture f;
    set_up(f);
    // The tasks' own items are the worker's to write; everything else of the game's must stay as it is.
    const auto without_items = [] {
        std::vector<uint8_t> bytes = snapshot();
        std::memset(bytes.data() + (kItems - kLow), 0, kTasks * 0x40);
        return bytes;
    };
    const std::vector<uint8_t> before = without_items();
    REQUIRE(game::split::begin_worker(kWorkerModule, kWorkerBlock, kWorkerCells, c::kWorld));
    // The worker's stack mirrors the game's: its current cell at the same depth, the game's cells and scratch copied.
    CHECK(f.dword(kWorkerModule + (mx::kCurrentCell - game::split::kModuleBegin)) == kWorkerBlock + 0x80 + 2 * 64);
    CHECK(f.dword(kWorkerModule + (mx::kCurrentCellPointer - game::split::kModuleBegin)) ==
          kWorkerModule + (mx::kCurrentCell - game::split::kModuleBegin));
    CHECK(test_support::same_bits(f.matrix_at(kWorkerBlock + 0x80 + 64), f.matrix_at(MatrixFixture::kFirst + 64)));
    CHECK(test_support::same_bits(f.matrix_at(kWorkerBlock), f.matrix_at(MatrixFixture::kBlock)));
    {
        Tagged worker(xmem::kSplitWorkerTag);
        run_task(f, 4, 2);
        CHECK(mx::current_matrix() == &f.matrix_at(kWorkerBlock + 0x80 + 2 * 64));
    }
    CHECK(without_items() == before);   // the world, the game's cells and its module block are untouched
    CHECK(game::split::g_worker.lists[4].first == entry_of(4));
    CHECK(game::split::g_worker.lists[2].first == node_of(4));
    CHECK(game::split::g_worker.scratch_written);
    REQUIRE(game::split::merge_worker());
    CHECK(f.at<uint32_t>(0x00232000 + 0x20) == entry_of(4));   // after the entry already on list 4
    CHECK(f.at<uint32_t>(c::kWorld + 0x18) == node_of(4));     // list 2 was empty: the head
    CHECK(f.at<c::World>(c::kWorld).node_list_last_links[2] == node_of(4) + 4);
    CHECK(f.at<uint32_t>(MatrixFixture::kCell) == MatrixFixture::kFirst + 2 * 64);
}

TEST_CASE("M25-D1: a worker that ran no task merges no matrix cell, and its depth stays the game's") {
    MatrixFixture f;
    set_up(f);
    REQUIRE(game::split::begin_worker(kWorkerModule, kWorkerBlock, kWorkerCells, c::kWorld));
    run_task(f, 0, 2);   // the game half writes its starting cell and two above
    const std::vector<uint8_t> after_game_half = snapshot();
    REQUIRE(game::split::merge_worker());
    CHECK(snapshot() == after_game_half);
}

TEST_CASE("M25-D1: begin_worker refuses a stack restore_stack swapped in, or one deeper than the worker's block") {
    MatrixFixture f;
    set_up(f);
    f.at<uint32_t>(game::math::kGeometryResult) = 0x12345678u;   // a copy would show at the worker module's start
    f.at<uint32_t>(MatrixFixture::kCell) = MatrixFixture::kFirst + 15 * 64;
    CHECK_FALSE(game::split::begin_worker(kWorkerModule, kWorkerBlock, 8, c::kWorld));   // depth 15 of 8 cells
    f.at<uint32_t>(MatrixFixture::kCell) = MatrixFixture::kFirst + 2 * 64;
    f.at<uint32_t>(mx::kCurrentCellPointer) = 0x0026F800;   // another stack's cell
    CHECK_FALSE(game::split::begin_worker(kWorkerModule, kWorkerBlock, kWorkerCells, c::kWorld));
    f.at<uint32_t>(mx::kCurrentCellPointer) = MatrixFixture::kCell;
    f.at<uint32_t>(MatrixFixture::kCell) = MatrixFixture::kFirst + 2 * 64 + 4;   // between two cells
    CHECK_FALSE(game::split::begin_worker(kWorkerModule, kWorkerBlock, kWorkerCells, c::kWorld));
    CHECK(f.dword(kWorkerModule) == 0u);   // nothing copied
}

TEST_CASE("M25-D1: the worker refuses the generator, saving the stack, look_at, another world's lists, the kernel and the task manager") {
    MatrixFixture f;
    test_support::FakeKernel kernel(f, 0x0026F800, 0x00270000);   // its fatal throws (game::unreachable)
    set_up(f);
    REQUIRE(game::split::begin_worker(kWorkerModule, kWorkerBlock, kWorkerCells, c::kWorld));
    Tagged worker(xmem::kSplitWorkerTag);
    CHECK_THROWS_WITH_AS(game::rng_next15(), doctest::Contains("split worker: the random-number generator"),
                         std::runtime_error);
    CHECK_THROWS_AS(game::rng_seed(1), std::runtime_error);
    CHECK_THROWS_AS(mx::save_stack(), std::runtime_error);
    CHECK_THROWS_AS(mx::create_stack(4), std::runtime_error);
    const game::Vector3 eye{0, 0, 0}, target{1, 0, 0};
    CHECK_THROWS_AS(mx::look_at(&eye, &target, 0), std::runtime_error);
    CHECK_THROWS_AS(game::math::save_angle_table(), std::runtime_error);
    CHECK_THROWS_AS(c::add_entry(&f.at<c::World>(0x00231000), &f.at<c::Entry>(entry_of(0))), std::runtime_error);
    // The kernel's services (the heap's critical section, virtual memory) and the task manager's mutators.
    CHECK_THROWS_WITH_AS(game::kernel::enter_critical_section(0x0026F900),
                         doctest::Contains("split worker: the kernel service enter_critical_section"), std::runtime_error);
    CHECK_THROWS_AS(game::task::kill(xmem::host<game::task::Task>(0x0026F900)), std::runtime_error);
}
