// Spec M25-D3, D4 (host_native/runtime/split_updates.h): the fork-join of an update run over hand-built tasks, with a
// fake update in place of the walk's (it appends the task's entry to the collision world, as 0x000AD7C0 does, and
// records the thread tag and the stack it ran with), in deterministic mode and with the worker thread; the join's
// register merge; the block's placement; the class table's state rule.
#include <doctest/doctest.h>
#include <game/recomp/cpu.h>
#include <game/recomp/ops.h>
#include <split_updates.h>
#include <xmem/guest.h>
#include <xmem/thread_tag.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "collision/collision.h"
#include "matrix/matrix.h"

namespace {

using game::recomp::Cpu;
using game::recomp::load32;
using game::recomp::store32;

// Guest addresses of the fixture, inside its 3 MB buffer: the tasks (n at kTasks + n * 0x100, each with a collision
// entry at +0x40), their vtables, the matrix stack's block, the worker's block, and the walk's stack.
constexpr uint32_t kTasks = 0x00200000;
constexpr uint32_t kVtables = 0x00010000;
constexpr uint32_t kOtherMethod = 0x00D00000;
constexpr uint32_t kMatrixBlock = 0x00265000;
constexpr uint32_t kWorkerBlock = 0x00280000;
constexpr uint32_t kEsp = 0x002F0000;
constexpr uint32_t kTib = 0x002F8000;   // the game thread's fs:[0] dword
constexpr uint32_t kMaxTasks = 32;

uint32_t task(uint32_t n) {
    return kTasks + n * 0x100;
}
uint32_t entry_of(uint32_t n) {
    return task(n) + 0x40;
}

// What each task's fake update saw.
std::atomic<uint32_t> g_tag[kMaxTasks];
std::atomic<uint32_t> g_esp[kMaxTasks];
std::atomic<int> g_updates{0};

// The walk's update of one task, faked: CALL's return address, matrix::load_identity, the entry appended to the
// collision world's list at +0x2C, a value in EDX that points into this thread's stack, then RET.
void fake_update(Cpu& c) {
    const uint32_t n = (c.esi - kTasks) / 0x100;
    g_tag[n] = xmem::thread_tag();
    c.esp -= 4;
    store32(c.esp, 0x0001108A);
    g_esp[n] = c.esp;
    game::matrix::load_identity();
    game::collision::add_entry(xmem::host<game::collision::World>(game::collision::kWorld),
                               xmem::host<game::collision::Entry>(entry_of(n)));
    c.edx = c.esp - 0x20;
    c.ecx = load32(c.esi + 0x28);
    c.esp += 4;
    g_updates.fetch_add(1);
}

struct Memory {
    std::vector<uint8_t> bytes = std::vector<uint8_t>(0x300000, 0);
    uintptr_t previous_base = xmem::base();
    Memory() {
        xmem::set_base(reinterpret_cast<uintptr_t>(bytes.data()));
        for (auto& t : g_tag) t = 0xFFFFFFFF;
        for (auto& e : g_esp) e = 0;
        g_updates = 0;
        // The matrix stack, two cells deep, as create_stack lays it out; the world's list at +0x2C empty.
        store32(game::matrix::kCurrentCellPointer, game::matrix::kCurrentCell);
        store32(game::matrix::kStackBlock, kMatrixBlock);
        store32(game::matrix::kScratchMatrix, kMatrixBlock);
        store32(game::matrix::kCurrentCell, kMatrixBlock + 0x80 + 2 * 64);
        store32(game::collision::kWorld + 0x20, game::collision::kWorld + 0x2C);
        store32(kTib, 0x002F0100);
    }
    ~Memory() { xmem::set_base(previous_base); }
    // Task n of the split class (0x000AD7C0) in state `state`, or of another class; linked after `previous`.
    static uint32_t add(uint32_t n, uint32_t previous, bool split_class = true, uint32_t state = 1) {
        const uint32_t t = task(n), vtable = kVtables + n * 0x20;
        store32(vtable + 4, split_class ? 0x000AD7C0u : kOtherMethod);
        store32(t, vtable);
        store32(t + 0x04, 0);
        store32(t + 0x28, 0);
        store32(t + 0x30, 0);
        store32(t + 0xF4, state);
        if (previous) store32(previous + 0x30, t);
        return t;
    }
    static Cpu walk_cpu(uint32_t first) {
        Cpu c;
        c.esp = kEsp;
        c.esi = first;
        c.eax = load32(first + 4);
        c.ebx = 0x0B0B0B0B;
        c.edi = 0x0D0D0D0D;
        c.ebp = 0x0E0E0E0E;
        c.tib_base = kTib;
        c.x87_status = 0x0001;   // the game half's IE
        return c;
    }
};

// Runs `count` split-class tasks through split_update_run with the split started in the given mode.
struct Started {
    explicit Started(bool deterministic) {
        native::SplitConfig config;
        config.block = kWorkerBlock;
        config.deterministic = deterministic;
        config.host_stack_bytes = 1u << 20;
        std::string error;
        REQUIRE_MESSAGE(native::start_split_updates(config, &fake_update, error), error);
    }
    ~Started() { native::stop_split_updates(); }
};

void check_run(bool deterministic) {
    Memory m;
    uint32_t previous = 0;
    for (uint32_t n = 0; n < 8; ++n) previous = Memory::add(n, previous);
    const uint32_t after = Memory::add(8, previous, false);   // another class ends the run
    Started started(deterministic);
    Cpu c = Memory::walk_cpu(task(0));
    REQUIRE(native::split_update_run(c));

    // Tasks 0-3 on the game thread (tag 0, the walk's stack); 4-7 with the worker's tag on the worker's stack.
    CHECK(g_updates == 8);
    for (uint32_t n = 0; n < 8; ++n) {
        CAPTURE(n);
        CHECK(g_tag[n] == (n < 4 ? 0u : xmem::kSplitWorkerTag));
        if (n < 4) CHECK(g_esp[n] == kEsp - 4);
        else CHECK(g_esp[n] == kWorkerBlock + native::kSplitBlockBytes - native::kSplitStackWindow - 4);
    }
    CHECK(load32(task(8) + 0x04) == 0u);   // the task after the run is the walk's, untouched
    CHECK(load32(after) == kVtables + 8 * 0x20);
    // The world's list holds the eight entries in task order, its last link at the last one's next link.
    uint32_t link = load32(game::collision::kWorld + 0x2C);
    for (uint32_t n = 0; n < 8; ++n) {
        CAPTURE(n);
        CHECK(link == entry_of(n));
        link = load32(link + 0x20);
    }
    CHECK(link == 0u);
    CHECK(load32(game::collision::kWorld + 0x20) == entry_of(7) + 0x20);
    // The Cpu as the serial walk leaves it after task 7: ESI that task, EDX moved from the worker's stack to the same
    // place under the walk's ESP, the callee-saved registers and ESP as they were, the IE flag kept.
    CHECK(c.esi == task(7));
    CHECK(c.esp == kEsp);
    CHECK(c.edx == kEsp - 4 - 0x20);
    CHECK(c.ebx == 0x0B0B0B0Bu);
    CHECK(c.tib_base == kTib);
    CHECK((c.x87_status & 1) == 1);
    CHECK(xmem::thread_tag() == 0u);
    const native::SplitCounts counts = native::split_counts();
    CHECK(counts.runs == 1);
    CHECK(counts.tasks == 8);
    CHECK(counts.worker_tasks == 4);
}

}  // namespace

TEST_CASE("M25-D4: deterministic mode runs the second half after the first on this thread, with the worker's tag") {
    check_run(true);
}

TEST_CASE("M25-D3: normal mode runs the second half on the worker thread and merges it the same way") {
    check_run(false);
}

TEST_CASE("M25-D3: a short run, a task with children or in a state its class excludes stays serial") {
    Memory m;
    Started started(true);
    uint32_t previous = 0;
    for (uint32_t n = 0; n < 5; ++n) previous = Memory::add(n, previous);   // five: below the minimum of six
    Cpu c = Memory::walk_cpu(task(0));
    CHECK_FALSE(native::split_update_run(c));
    for (uint32_t n = 1; n < 5; ++n) {   // the walk updates them one by one; none is offered again
        c.esi = task(n);
        CHECK_FALSE(native::split_update_run(c));
    }
    CHECK(native::split_counts().short_runs == 1);
    CHECK(g_updates == 0);

    // Seven, but the fourth in state 6 (its kill path) and the sixth with a child: runs of three, one and one.
    Memory m2;
    previous = 0;
    for (uint32_t n = 0; n < 7; ++n) previous = Memory::add(n, previous, true, n == 3 ? 6u : 2u);
    store32(task(5) + 0x28, task(20));
    Cpu c2 = Memory::walk_cpu(task(0));
    CHECK_FALSE(native::split_update_run(c2));
    CHECK(g_updates == 0);
}

TEST_CASE("M25-D3: 0x000AD7C0's states 1, 2, 3 and 5 qualify, and 4 until its counter reaches 0x258") {
    Memory m;
    const uint32_t t = Memory::add(0, 0);
    const auto state = [t](uint32_t s, uint32_t counter = 0) {
        store32(t + 0xF4, s);
        store32(t + 0xF8, counter);
        return native::qualifies_0x000AD7C0(t);
    };
    CHECK_FALSE(state(0));
    CHECK(state(1));
    CHECK(state(2));
    CHECK(state(3));
    CHECK(state(4, 0x257));
    CHECK_FALSE(state(4, 0x258));   // INC makes it 0x259, above 0x258: the call to 0x000BA800 runs
    CHECK(state(5));
    CHECK_FALSE(state(6));
    CHECK_FALSE(state(7));
}

TEST_CASE("M25-D3: the join's register merge moves worker-stack pointers and keeps both halves' sticky flags") {
    Cpu game;
    game.esp = 0x1000;
    game.fs_base = 0x2000;
    game.tib_base = 0x2000;
    game.x87_status = 0x4021;   // C3, PE and IE
    game.eax = 0x11111111;
    Cpu worker;
    worker.esp = 0x8F00;
    worker.fs_base = 0x2000;
    worker.tib_base = 0x9100;
    worker.x87_status = 0x0102;   // C0 and DE
    worker.eax = 0x8E00;          // inside the worker's stack [0x8000, 0x9000)
    worker.ecx = 0x9000;          // just past it
    worker.ebp = 0x7FFF;          // just below it
    worker.st0 = 2.5;
    native::merge_split_registers(game, worker, 0x1000, 0x8F00, 0x8000, 0x9000);
    CHECK(game.esp == 0x1000);
    CHECK(game.tib_base == 0x2000);
    CHECK(game.eax == 0x0F00);
    CHECK(game.ecx == 0x9000);
    CHECK(game.ebp == 0x7FFF);
    CHECK(game.x87_status == 0x0123);   // the worker's condition bits, both halves' sticky flags
    CHECK(game.st0 == 2.5);
}

TEST_CASE("M25-D3: the worker's block lies at the first 64 KB boundary after the XBE image, if it fits") {
    CHECK(native::split_block_address(0x002B1234, 0x00400000) == 0x002C0000u);
    CHECK(native::split_block_address(0x002C0000, 0x00400000) == 0x002C0000u);
    CHECK(native::split_block_address(0x003F0000, 0x00400000) == 0u);   // 0x21000 bytes do not fit below 0x00400000
}
