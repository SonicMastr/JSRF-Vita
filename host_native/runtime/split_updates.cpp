#include "split_updates.h"

#include <game/recomp/runtime.h>
#include <xmem/thread_tag.h>

#include <atomic>
#include <cstdio>
#include <cstring>

#include "collision/collision.h"
#include "guest_calls.h"
#include "split/split.h"

namespace native {
namespace {

using game::recomp::Cpu;
using game::recomp::load32;

constexpr uint32_t kTaskFlags = 0x04;         // bit 31: killed (the walk skips the task and its children)
constexpr uint32_t kTaskFirstChild = 0x28;
constexpr uint32_t kTaskNextSibling = 0x30;
constexpr uint32_t kKilled = 0x80000000u;
constexpr uint32_t kUpdateMethod = 0x04;      // the update method's vtable offset (0x00011087: CALL [EAX+4])

// A semaphore wait with no deadline, in long steps (xplat's waits take one).
constexpr uint64_t kWaitStepNs = 1000000000ull;
void wait_for(xplat_semaphore* s) {
    while (!xplat_semaphore_wait_timeout_ns(s, kWaitStepNs)) {
    }
}

// The second half: its tasks and the registers it starts with. The game thread writes it before it posts `posted`
// and reads it after it takes `done`; the worker reads it after `posted` and writes `cpu` before `done`.
struct Half {
    const uint32_t* tasks = nullptr;
    uint32_t count = 0;
    Cpu cpu;
};

struct State {
    bool on = false;
    SplitConfig config;
    SplitTaskRunner runner = nullptr;
    // Normal mode's worker.
    xplat_thread* thread = nullptr;
    xplat_semaphore* posted = nullptr;
    xplat_semaphore* done = nullptr;
    bool stopping = false;
    Half half;
    // The game thread's own (only it reads or writes these).
    bool active = false;          // a split run is open: a child walk inside it is not split again
    uint32_t serial_left = 0;     // siblings of a short run still to come: the hook says no without scanning
    uint32_t run[kSplitMaximumRun] = {};
    uint32_t links[kSplitMaximumRun] = {};
    SplitCounts counts;
};
State g;

// The task's update method: the +4 of its vtable.
uint32_t update_method(uint32_t task) {
    return load32(load32(task) + kUpdateMethod);
}

// Whether `task` may be in a split run: not killed, no children, a split class's method and a state its class allows.
bool splittable(uint32_t task) {
    if ((load32(task + kTaskFlags) & kKilled) != 0 || load32(task + kTaskFirstChild) != 0) return false;
    const uint32_t method = update_method(task);
    for (const SplitClass& cls : kSplitClasses)
        if (cls.method == method) return cls.qualifies(task);
    return false;
}

// One half's tasks, as the walk updates siblings: each that is not killed when its turn comes (an earlier task of the
// same half may kill it, as in the serial walk) gets the walk's update, children included.
void run_half(Cpu& c, const uint32_t* tasks, uint32_t count) {
    for (uint32_t i = 0; i < count; ++i) {
        c.esi = tasks[i];
        c.eax = load32(c.esi + kTaskFlags);   // 0x00011077: MOV EAX,[ESI+4]; TEST EAX,EAX; JS
        if ((c.eax & kKilled) != 0) continue;
        g.runner(c);
    }
}

int worker_main(void*) {
    xmem::set_thread_tag(xmem::kSplitWorkerTag);
    const xmem::GuestAddr block = g.config.block;
    Cpu& mine = adopt_thread_cpu(block + kSplitBlockBytes, 0, block + kSplitTibOffset);
    for (;;) {
        wait_for(g.posted);
        if (g.stopping) return 0;
        mine = g.half.cpu;
        run_half(mine, g.half.tasks, g.half.count);
        g.half.cpu = mine;
        xplat_semaphore_post(g.done);
    }
}

// Spec M25-D1's premises, checked at each join; a broken one stops the run with a line naming it.
[[noreturn]] void premise_broken(const char* what) {
    game::split::unsupported(what);
}

}  // namespace

bool qualifies_0x000AD7C0(uint32_t task) {
    const uint32_t state = load32(task + 0xF4);
    if (state == 1 || state == 2 || state == 3 || state == 5) return true;
    return state == 4 && load32(task + 0xF8) < 0x258;   // 0x000AD9EB..0x000AD9FF: INC; CMP 0x258; JBE skips the call
}

uint32_t split_block_address(uint32_t image_end, uint32_t image_area_end) {
    const uint64_t at = (uint64_t(image_end) + 0xFFFF) & ~uint64_t(0xFFFF);
    if (at + kSplitBlockBytes > image_area_end) return 0;
    return uint32_t(at);
}

bool start_split_updates(const SplitConfig& config, SplitTaskRunner runner, std::string& error) {
    if (g.on) return true;
    if (config.block == 0 || !runner) {
        error = "split updates: no guest block for the worker";
        return false;
    }
    g.config = config;
    g.runner = runner;
    g.counts = SplitCounts{};
    g.active = false;
    g.serial_left = 0;
    if (!config.deterministic) {
        g.stopping = false;
        g.posted = xplat_semaphore_create(0);
        g.done = xplat_semaphore_create(0);
        if (g.posted && g.done)
            g.thread = xplat_thread_create_placed(&worker_main, nullptr, config.host_stack_bytes, "split worker",
                                                  config.placement);
        if (!g.thread) {
            error = "split updates: cannot start the worker";
            stop_split_updates();
            return false;
        }
    }
    g.on = true;
    return true;
}

void stop_split_updates() {
    if (g.thread) {
        g.stopping = true;
        xplat_semaphore_post(g.posted);
        xplat_thread_join(g.thread);
        g.thread = nullptr;
    }
    if (g.posted) xplat_semaphore_destroy(g.posted);
    if (g.done) xplat_semaphore_destroy(g.done);
    g.posted = g.done = nullptr;
    g.on = false;
}

bool split_updates_on() {
    return g.on;
}

void merge_split_registers(Cpu& game, const Cpu& worker, uint32_t game_esp, uint32_t worker_esp, uint32_t stack_low,
                           uint32_t stack_high) {
    const uint32_t esp = game.esp, fs_base = game.fs_base, tib_base = game.tib_base;
    const uint16_t sticky = game.x87_status & 0x3F;
    game = worker;
    game.esp = esp;
    game.fs_base = fs_base;
    game.tib_base = tib_base;
    game.x87_status = uint16_t(game.x87_status | sticky);
    for (uint32_t* r : {&game.eax, &game.ecx, &game.edx, &game.ebx, &game.ebp, &game.esi, &game.edi})
        if (*r >= stack_low && *r < stack_high) *r = *r - worker_esp + game_esp;
}

bool split_update_run(Cpu& c) {
    if (!g.on || g.active || xmem::thread_tag() == xmem::kSplitWorkerTag) return false;
    if (g.serial_left > 0) {
        --g.serial_left;
        return false;
    }
    // The run: this task and the siblings after it that qualify, each read before anything runs.
    uint32_t n = 0;
    for (uint32_t t = c.esi; t != 0 && n < kSplitMaximumRun && splittable(t); t = load32(t + kTaskNextSibling)) {
        g.run[n] = t;
        g.links[n] = load32(t + kTaskNextSibling);
        ++n;
    }
    if (n == 0) return false;
    if (n < kSplitMinimumRun) {
        ++g.counts.short_runs;
        g.serial_left = n - 1;
        return false;
    }
    const xmem::GuestAddr block = g.config.block;
    const uint32_t depth = game::split::game_stack_depth();
    if (!game::split::begin_worker(block + kSplitModuleOffset, block + kSplitMatricesOffset, kSplitCells,
                                   game::collision::kWorld)) {
        ++g.counts.refused;
        g.serial_left = n - 1;
        return false;
    }
    g.active = true;
    const uint32_t first_half = n / 2;

    // The second half's registers: the game thread's now, with ESP at the top of the worker's stack below a copy of the
    // game stack's top kSplitStackWindow bytes, and fs:[0] at the worker's TIB dword, a copy of the game thread's.
    const uint32_t game_esp = c.esp;
    const uint32_t stack_high = block + kSplitBlockBytes;
    const uint32_t worker_esp = stack_high - kSplitStackWindow;
    std::memcpy(xmem::host<uint8_t>(worker_esp), xmem::host<const uint8_t>(game_esp), kSplitStackWindow);
    *xmem::host<uint32_t>(block + kSplitTibOffset) = load32(c.tib_base);
    g.half.tasks = g.run + first_half;
    g.half.count = n - first_half;
    g.half.cpu = c;
    g.half.cpu.esp = worker_esp;
    g.half.cpu.tib_base = block + kSplitTibOffset;

    if (!g.config.deterministic) {
        xplat_semaphore_post(g.posted);
        run_half(c, g.run, first_half);
        const uint64_t start = xplat_monotonic_ns();
        wait_for(g.done);
        g.counts.waited_ns += xplat_monotonic_ns() - start;
    } else {
        // Spec M25-D4: the second half after the first, on this thread, with the worker's tag, registers and stack. The
        // walk's Cpu is this thread's thread_cpu(), which the guest-call service reads, so the half runs in it.
        run_half(c, g.run, first_half);
        const Cpu game_after_first = c;
        xmem::set_thread_tag(xmem::kSplitWorkerTag);
        c = g.half.cpu;
        run_half(c, g.half.tasks, g.half.count);
        g.half.cpu = c;
        xmem::set_thread_tag(0);
        c = game_after_first;
    }

    // The join. Each half left the matrix stack at its starting depth and its stack pointer where it was; the run's
    // links are what they were (no task of the run moved or freed a sibling); then the merge.
    if (game::split::game_stack_depth() != depth) premise_broken("an update task that leaves the matrix stack deeper");
    if (g.half.cpu.esp != worker_esp) premise_broken("an update task that leaves ESP moved");
    // No qualifying state kills a task (the class table), so a killed task of the run was killed by the other half
    // beside it, which the serial walk would have skipped.
    for (uint32_t i = 0; i < n; ++i)
        if (load32(g.run[i] + kTaskNextSibling) != g.links[i] || load32(g.run[i] + kTaskFirstChild) != 0 ||
            (load32(g.run[i] + kTaskFlags) & kKilled) != 0)
            premise_broken("an update task that changes the sibling list, adds children or kills a task during a split run");
    if (load32(block + kSplitTibOffset) != load32(c.tib_base)) premise_broken("an exception frame left open");
    if (!game::split::merge_worker()) premise_broken("a matrix stack the worker swapped");
    merge_split_registers(c, g.half.cpu, game_esp, worker_esp, block + kSplitStackOffset, stack_high);
    c.esi = g.run[n - 1];   // the second half's last task, as the worker left it in ESI

    ++g.counts.runs;
    g.counts.tasks += n;
    g.counts.worker_tasks += n - first_half;
    g.active = false;
    return true;
}

SplitCounts split_counts() {
    return g.counts;
}

}  // namespace native
