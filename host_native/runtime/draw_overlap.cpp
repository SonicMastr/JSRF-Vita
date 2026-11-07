#include "draw_overlap.h"

#include <game/recomp/runtime.h>
#include <xkrnl/functions.h>
#include <xkrnl/kernel.h>
#include <xkrnl/thread_layout.h>
#include <xmem/thread_tag.h>
#include <xplat/xplat.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <initializer_list>
#include <cstdlib>
#include <string>
#include <cstring>
#include <exception>
#include <new>
#include <utility>
#include <vector>

#include "deferred_free.h"
#include "early_visibility.h"
#include "reverse_classes.h"
#include "guest_calls.h"
#include "matrix/matrix.h"
#include "object_snapshot.h"
#include "overrides.h"
#include "page_census.h"
#include "pose_snapshot.h"
#include "snapshot_gate.h"
#include "task/task.h"

namespace native {
namespace {

using game::recomp::Cpu;
using game::recomp::DispatchEntry;
using game::recomp::Function;
using game::recomp::load32;
using game::recomp::store32;

// The game object's fields the turn's tail and end use (spec M19, "The frame"; facts note 2026-10-18 §1).
constexpr uint32_t kSkipPresent = 0x74;   // set by the update for a tick that presents nothing
constexpr uint32_t kPacingMode = 0x94;    // non-zero: pacing mode 1, the turn waits for the vblank instead of drawing
constexpr uint32_t kTicks = 0x87E0;       // incremented at the turn's end (0x00013F5C)
constexpr uint32_t kFrames = 0x87E4;
constexpr uint32_t kGameBytes = 0x8800;   // the game object copied for the draw (the debug text reads up to +0x87E4)      // incremented at the turn's end (0x00013F69)

// The frame at 0x00013B24: the turn's three PUSHes (EBX, EBP, ESI at 0x00013A80..0x00013A82) and its return address.
constexpr uint32_t kFrameBytes = 16;
// The draw thread's guest stack: as deep as the game thread's tail needs (the draw's deepest call chain is well under
// it: stage 1 ran the tail on the game thread's stack, whose block is this size too).
constexpr uint32_t kDrawStackBytes = 0x40000;
// The draw thread's guest block: the matrix stack's globals at +0, its thread handle at +0x80, its matrices at +0x100
// (init_thread_stack: two scratch matrices and kGameStackDepth rounded up, 0x480 bytes).
constexpr uint32_t kBlockBytes = 0x1000;
constexpr uint32_t kHandleOffset = 0x80;
constexpr uint32_t kMatricesOffset = 0x100;
// The kept calls' replay stack: the block's top, above the matrices (0x100 + 0x480); a stdcall of a few dwords needs
// only its arguments and return address here.
constexpr uint32_t kReplayStackTop = kBlockBytes;

// The kept calls' wrappers, one per wrapped address (a slot holds a plain function pointer).
constexpr size_t kMaxDeferred = 8;
constexpr uint32_t kMaxArguments = 4;
struct KeptCall {
    size_t index;
    uint32_t arguments[kMaxArguments];
};

constexpr uint64_t kWaitStepNs = 1000000000ull;
void wait_for(xplat_semaphore* s) {
    while (!xplat_semaphore_wait_timeout_ns(s, kWaitStepNs)) {
    }
}

struct Job {
    Cpu cpu;                      // the game thread's registers at 0x00013B24
    uint8_t frame[kFrameBytes];   // the frame's four dwords
    uint32_t skip_present = 0;    // game+0x74 when the job was posted
};

struct Overlap {
    OverlapAddresses addresses;
    OverlapHooks hooks;
    Function tail = nullptr;               // what the tail's slot held: its translation
    Function present_decision = nullptr;   // and the Present decision's
    Function end = nullptr;                // and the end's
    Function scene_draw = nullptr;         // and 0x00013930's (the native scene draw runs it off the draw thread)
    Function* end_slot = nullptr;          // read at each call, as the translation's tail call reads it
    xkrnl::ThreadIdentity game = nullptr;  // the thread that posts the jobs: the first that reaches the tail
    xmem::GuestAddr block = 0;             // the draw thread's guest block, once made
    bool unavailable = false;              // making it failed: every tail runs inline
    xplat_semaphore* posted = nullptr;
    xplat_semaphore* done = nullptr;
    xplat_semaphore* started = nullptr;
    xplat_semaphore* exited = nullptr;
    bool stopping = false;
    std::atomic<bool> open{false};
    bool merge_pending = false;   // a join in the middle of a tick closed the job: its merge waits for the next tick boundary (game thread only)
    const ReverseClass* classes = kReverseClasses;   // the gated classes (install_reverse_gates may name another table: the tests)
    size_t class_count = kReverseClassCount;
    static constexpr size_t kMaxGated = 2 * kReverseClassCount;
    uint32_t gate_methods[kMaxGated] = {};            // the wrapped methods and what their slots held
    Function gate_originals[kMaxGated] = {};
    size_t gate_used = 0;
    bool class_started[kReverseClassCount] = {};   // a method of the class has run in the current tick (the game thread's; reset at each tick's tail)
    bool class_merged[kReverseClassCount] = {};    // the open job's entries of the class are merged (reverse_gate_wait); reset at the post (game thread only)
    Job job;
    Function deferred[kMaxDeferred] = {};
    uint32_t deferred_arguments[kMaxDeferred] = {};
    size_t deferred_used = 0;
    std::vector<KeptCall> kept;   // the game thread's only
    // The draw thread's own: its stack's top and fs: bases (thread_cpu() on its first use).
    uint32_t draw_stack_top = 0;
    // The part-2 gate (draw_part2_gate): 0 the job's start, 1 the draw thread is parked at the gate, 2 released.
    std::atomic<int> gate{0};
    uint64_t gate_pass_ns = 0;   // when it passed
    uint64_t job_start_ns = 0;
    bool gate_reached = false;   // the draw thread's: it has passed the gate in this job (reset at the post, the draw idle)
    xplat_semaphore* gate_sem = nullptr;
    uint64_t post_ns = 0;                  // when the open job was posted (the join counts' "since the post")
    uint64_t last_gate_release_ns = 0;     // when the game thread's last waited reverse gate let it go since the post; 0: none
    std::atomic<uint32_t> passes_started{0xFFFFFFFFu};   // spec M19-D10: the passes (flags masks, ORed) the open job's draw has begun; all set once it ends (reset at the post)
    std::atomic<uint32_t> visibility_published{0xFFFFFFFFu};   // spec M19-D17: the classes (bit i: classes[i]) whose visibility calls the open job made early; all set once it ends
    std::atomic<bool> finished{false};     // the draw thread ran the open job to its end (set before `done` is posted)
    std::atomic<uint64_t> last_tail_ns{3000000};   // the last job's part 2 (the gate to the end), 3 ms until measured
    uint64_t model_part1_ns = 0, model_part2_ns = 0;   // JSRF_OVERLAP_SLOW: a PC model of the Vita's draw (see install_draw_overlap)
    std::atomic<uint64_t> job_ns[2] = {0, 0};   // the last two jobs' post-to-end times (the draw thread writes, the game thread reads)
    uint64_t last_finish_ns = 0;           // the draw thread's: when the last job ended
    std::atomic<bool> read_done{false};    // the draw has made the tick hook call after the tail's first reads (set by the marker)
    xplat_semaphore* read_sem = nullptr;
    Function viewport_original = nullptr;  // 0x00012C80's and the flag setter's slots, as they were
    Function flag_setter_original = nullptr;
    std::atomic<uint32_t> flag_sets{0};    // calls of the flag setter off the draw thread (the game thread's)
    uint32_t job_flag = 0;                 // game+0x78 when the job was posted
    Function tick_slot = nullptr;          // what the tick hook's slot held
    uint64_t last_exit_ns = 0;             // the game thread left the last tail at this time: the next tail's tick began then
    uint32_t draw_fs_base = 0;
    uint32_t draw_tib_base = 0;
    OverlapCounts counts;
};
Overlap g;

void push(Cpu& c, uint32_t value) {
    c.esp -= 4;
    store32(c.esp, value);
}
uint32_t pop(Cpu& c) {
    const uint32_t value = load32(c.esp);
    c.esp += 4;
    return value;
}

// The draw thread's job: the tail, on the thread's own guest stack with the frame copied to its top, so the turn's
// POPs and RET (in the end's override) leave ESP at the top again.
void run_job(Cpu& mine) {
    page_census_mark_draw_thread(true);   // the part-2 gate marks it off for the rest of a job (nothing overlaps it)
    mine = g.job.cpu;
    mine.fs_base = g.draw_fs_base;
    mine.tib_base = g.draw_tib_base;
    mine.esp = g.draw_stack_top - kFrameBytes;
    std::memcpy(xmem::host<uint8_t>(mine.esp), g.job.frame, kFrameBytes);
    g.tail(mine);
}

uint32_t draw_thread_main(const uint32_t*, uint32_t) {
    xmem::set_thread_tag(xmem::kDrawThreadTag);
    Cpu& mine = thread_cpu();   // first use: the floating-point environment, this thread's guest stack and KPCR
    g.draw_stack_top = mine.esp;
    g.draw_fs_base = mine.fs_base;
    g.draw_tib_base = mine.tib_base;
    page_census_mark_draw_thread(true);   // spec M19-D6's census
    if (g.hooks.draw_thread_started) g.hooks.draw_thread_started();
    xplat_semaphore_post(g.started);
    for (;;) {
        wait_for(g.posted);
        if (g.stopping) break;
        g.job_start_ns = xplat_monotonic_ns();
        if (g.last_finish_ns) {
            g.counts.gap_ns += g.job_start_ns - g.last_finish_ns;
            ++g.counts.gaps;
        }
        if (g.model_part1_ns) xplat_sleep_ns(g.model_part1_ns);   // the draw's work before the gate
        run_job(mine);
        early_visibility_job_end();
        ++g.counts.job_runs;
        g.counts.job_run_ns += xplat_monotonic_ns() - g.job_start_ns;
        if (g.gate_reached) {
            const uint64_t tail_ns = xplat_monotonic_ns() - g.gate_pass_ns;
            g.counts.part2_ns += tail_ns;
            g.last_tail_ns.store(tail_ns, std::memory_order_relaxed);
        }
        // The job's length from its post: a frame whose draw alone outlasts the budget cannot take a second tick beside it, because
        // the ticks slow the draw (the device's heavy scene: part 1 35 ms alone, 43 ms beside two ticks).
        g.job_ns[1].store(g.job_ns[0].load(std::memory_order_relaxed), std::memory_order_relaxed);
        g.job_ns[0].store(xplat_monotonic_ns() - g.post_ns, std::memory_order_relaxed);
        g.last_finish_ns = xplat_monotonic_ns();
        g.finished.store(true, std::memory_order_release);
        g.passes_started.store(0xFFFFFFFFu, std::memory_order_release);
        g.visibility_published.store(0xFFFFFFFFu, std::memory_order_release);
        xplat_semaphore_post(g.done);
    }
    xplat_semaphore_post(g.exited);
    return 0;
}

// A wrapped state call (install_deferred_calls).
template <size_t I>
void deferred_wrapper(Cpu& c) {
    if (!g.open.load(std::memory_order_relaxed) || xmem::thread_tag() == xmem::kDrawThreadTag ||
        xkrnl::current_thread_identity() != g.game) {
        g.deferred[I](c);
        return;
    }
    KeptCall kept{I, {}};
    const uint32_t count = g.deferred_arguments[I];
    for (uint32_t k = 0; k < count; ++k) kept.arguments[k] = load32(c.esp + 4 + 4 * k);
    g.kept.push_back(kept);
    c.esp += 4 + 4 * count;   // RET 4n: the return address and the arguments
}
template <size_t... I>
constexpr std::array<Function, sizeof...(I)> make_deferred_wrappers(std::index_sequence<I...>) {
    return {&deferred_wrapper<I>...};
}
constexpr auto kDeferredWrappers = make_deferred_wrappers(std::make_index_sequence<kMaxDeferred>{});

// At the join, on the game thread: each kept call, in order, with its arguments on the replay stack.
void make_kept_calls() {
    if (g.kept.empty()) return;
    Cpu r = thread_cpu();
    for (const KeptCall& kept : g.kept) {
        r.esp = g.block + kReplayStackTop;
        for (uint32_t k = g.deferred_arguments[kept.index]; k-- > 0;) push(r, kept.arguments[k]);
        push(r, kHostReturnAddress);
        g.deferred[kept.index](r);
    }
    g.counts.deferred_calls += g.kept.size();
    g.kept.clear();
}

// The draw thread and its guest block, made at the first post (on the game thread, a guest thread of the kernel).
bool prepare_draw_thread() {
    if (g.block) return true;
    if (g.unavailable) return false;
    g.unavailable = true;   // until everything below succeeds
    xmem::GuestAddr base = 0;
    uint32_t size = kBlockBytes;
    // MEM_RESERVE | MEM_COMMIT (0x2000 | 0x1000), PAGE_READWRITE (4): the XDK's values (xkrnl's mm_constants.h).
    if (xkrnl::allocate_virtual_memory(base, 0, size, 0x3000, 0x04) < 0 || base == 0) {
        std::fprintf(stderr, "native draw overlap: no guest memory for the draw thread; every tail runs inline\n");
        return false;
    }
    game::matrix::init_thread_stack(base, base + kMatricesOffset, game::matrix::kGameStackDepth);
    game::matrix::g_copy_stack_globals = base;
    const xmem::GuestAddr start = xkrnl::host_routine(&draw_thread_main);
    xkrnl::set_draw_start_routine(start);
    const xkrnl::NTSTATUS status = xkrnl::PsCreateSystemThreadEx(
        xmem::GuestPtr<xkrnl::HANDLE>::at(base + kHandleOffset), 0, kDrawStackBytes, load32(g.addresses.tls_size),
        nullptr, start, 0, xkrnl::FALSE, xkrnl::FALSE, 0);
    if (status < 0) {
        std::fprintf(stderr, "native draw overlap: the draw thread was not created (0x%08X); every tail runs inline\n",
                     unsigned(status));
        return false;
    }
    wait_for(g.started);
    g.block = base;
    g.unavailable = false;
    return true;
}

// 0x00013F5C..0x00013F79 on the game thread, for a tick whose draw is posted or skipped: MOV ECX,[ESI+0x87E0]; MOV
// EAX,[ESI+0x87E4]; INC ECX; INC EAX; the two stores; POP ESI; POP EBP; POP EBX; RET.
void end_turn_on_game_thread(Cpu& c, uint32_t game) {
    const uint32_t ticks = load32(game + kTicks) + 1;
    const uint32_t frames = load32(game + kFrames) + 1;
    store32(game + kTicks, ticks);
    store32(game + kFrames, frames);
    c.ecx = ticks;
    c.eax = frames;
    c.esi = pop(c);
    c.ebp = pop(c);
    c.ebx = pop(c);
    c.esp += 4;
    c.returns_float = 0;
}

// 0x000129B0 (the flag setter): counted off the draw thread, then what it did.
void flag_setter_override(Cpu& c) {
    if (xmem::thread_tag() != xmem::kDrawThreadTag) g.flag_sets.fetch_add(1, std::memory_order_relaxed);
    g.flag_setter_original(c);
}

// 0x00012C80 (the viewport pass) on the draw thread: the word the update clears at each start holds the value of the tick the job draws
// while the pass runs. The word is put back as it stood before, unless the update stored it meanwhile (the setter was called: it stores 1),
// in which case that store stays. Nothing else reads the word, so nothing else sees the value borrowed.
void viewport_override(Cpu& c) {
    if (xmem::thread_tag() != xmem::kDrawThreadTag) {
        g.viewport_original(c);
        return;
    }
    // Spec M19-D17: the visibility calls of the reverse classes this pass will make, made first; their gates open here.
    // (In the audit the pre-walk and its checks run, the gates do not open early.)
    if (const uint32_t called = early_visibility_prewalk(c); called && !early_visibility_audit()) draw_visibility_published(called);
    std::atomic<uint32_t>* word = reinterpret_cast<std::atomic<uint32_t>*>(xmem::host<uint32_t>(c.ecx + g.addresses.viewport_flag_offset));
    const uint32_t sets_before = g.flag_sets.load(std::memory_order_relaxed);
    const uint32_t saved = word->exchange(g.job_flag, std::memory_order_acq_rel);
    g.viewport_original(c);
    const uint32_t sets_after = g.flag_sets.load(std::memory_order_relaxed);
    // The update has set the flag since (1) or has not: put back what it had, or 1.
    uint32_t expected = g.job_flag;
    const uint32_t restored = sets_after != sets_before ? 1u : saved;
    word->compare_exchange_strong(expected, restored, std::memory_order_acq_rel);   // a different value there is a later store of the update's
    ++g.counts.viewport_flag_passes;
}

// The tick hook's slot (0x0015FA20): on the draw thread the first call of a job says that the tail's first reads are done.
void tick_marker_override(Cpu& c) {
    if (xmem::thread_tag() == xmem::kDrawThreadTag && !g.read_done.exchange(true, std::memory_order_acq_rel))
        xplat_semaphore_post(g.read_sem);
    g.tick_slot(c);
}

// An exception in the copies: said once, with where it was; the copies are off for the rest of the run (the gate-only overlap).
void copies_failed(const char* where, const char* what) {
    char text[200];
    std::snprintf(text, sizeof text, "overlap copies: %s threw (%s); the copies are off from here", where, what);
    if (g.hooks.report) g.hooks.report(text);
    object_snapshot_disable();
    pose_snapshot_disable();
}

// 0x00013B24 (see draw_overlap.h).
void tail_override(Cpu& c) {
    if (!g.game) g.game = xkrnl::current_thread_identity();
    const uint32_t game = c.esi;
    for (bool& started : g.class_started) started = false;   // a new tick follows this tail
    // Spec M19-D5: the draw thread is still on the last tick and catch-up would leave this one unpresented anyway (game+0x74
    // is set, and stays set: the next turn's PRE clears it). Nothing is posted, so nothing is presented or joined; the
    // game thread's matrix stack stays the copy it already uses, and the tick's state calls and frees are kept with the
    // open job's. Not in pacing mode 1, which draws inline.
    // The hook runs on every mode-0 tick, drawn or not: it keeps the catch-up policy's count of the ticks (draw_tick.h).
    const uint64_t now = xplat_monotonic_ns();
    const bool mode0 = load32(game + kPacingMode) == 0;
    if (mode0) ++g.counts.ticks;
    const bool asked = g.hooks.skip_draw_asked && mode0 && g.hooks.skip_draw_asked();
    if (asked && g.open.load(std::memory_order_relaxed)) {
        // Adaptive ticks (spec M19-D8): the tick that just ended cost now - last_exit; another fits when it would end before the
        // frame's budget, counted from the open job's post, less the tail the job still has to run.
        const uint64_t cost = g.last_exit_ns ? now - g.last_exit_ns : 0;
        const uint64_t slowest_job = std::max(g.job_ns[0].load(std::memory_order_relaxed), g.job_ns[1].load(std::memory_order_relaxed));
        const bool fits = g.hooks.frame_budget_ns == 0 ||
                          (slowest_job <= g.hooks.frame_budget_ns &&
                           now + cost + g.last_tail_ns.load(std::memory_order_relaxed) <= g.post_ns + g.hooks.frame_budget_ns);
        if (fits) {
            ++g.counts.skipped_draws;
            // A tick boundary: the update is idle. Release the draw thread when it is parked at its gate, or has finished.
            if (g.gate.load(std::memory_order_relaxed) == 1 || g.finished.load(std::memory_order_acquire))
                join_draw_job(JoinReason::Boundary);
            end_turn_on_game_thread(c, game);
            g.last_exit_ns = xplat_monotonic_ns();
            return;
        }
        ++g.counts.not_fitting;
    }
    join_draw_job(JoinReason::Turn);
    if (load32(game + kPacingMode) != 0 || !prepare_draw_thread() ||
        !game::matrix::copy_thread_stack(g.addresses.matrix_globals, g.block, game::matrix::kGameStackDepth)) {
        ++g.counts.inline_tails;
        g.tail(c);
        g.last_exit_ns = 0;   // the next tick's cost is not measured across an inline tail
        return;
    }
    g.job.cpu = c;
    std::memcpy(g.job.frame, xmem::host<const uint8_t>(c.esp), kFrameBytes);
    g.job.skip_present = load32(game + kSkipPresent);
    if (g.addresses.viewport_draw) g.job_flag = load32(game + g.addresses.viewport_flag_offset);
    // Spec M19-D8: the draw's view of the update's state (the objects and the poses it reads) is taken from the live state while the draw
    // already runs: the job is posted first and the draw waits at the snapshot gate only if it reaches a copied read before the copies are
    // done. Nothing of the update runs until this tail returns, so the copies see the state the update ended with. (The game object
    // itself is not copied: the draw's lists are rooted in it, so its address is its identity; see the spec.)
    const uint64_t prep_start = xplat_monotonic_ns();
    const bool copies = object_snapshot_installed() || pose_snapshot_installed();
    if (copies) snapshot_gate_begin();
    end_turn_on_game_thread(c, game);
    if (g.hooks.front_to_draw) g.hooks.front_to_draw();
    // From here to the join the game thread works on the matrix stack's copy, which copy_thread_stack (in the test
    // above) has just made the real stack's state; the draw keeps the real one (game/src/matrix/matrix.h).
    page_census_job_posted(c.eax - 1);   // spec M19-D6's census: the window of this job opens (the game's frame counter)
    xmem::set_thread_tag(xmem::kMatrixCopyTag);
    begin_deferring_frees();
    g.post_ns = xplat_monotonic_ns();
    if (g.last_gate_release_ns) {
        ++g.counts.gated_posts;
        g.counts.gate_to_post_ns += g.post_ns - g.last_gate_release_ns;
        g.last_gate_release_ns = 0;
    }
    g.gate.store(0, std::memory_order_relaxed);
    g.gate_reached = false;
    g.finished.store(false, std::memory_order_relaxed);
    g.read_done.store(false, std::memory_order_relaxed);
    g.passes_started.store(0, std::memory_order_relaxed);
    g.visibility_published.store(0, std::memory_order_relaxed);
    for (bool& merged : g.class_merged) merged = false;
    g.open.store(true, std::memory_order_relaxed);
    ++g.counts.jobs;
    g.counts.post_prep_ns += xplat_monotonic_ns() - prep_start;
    xplat_semaphore_post(g.posted);
    if (copies) {
        const uint64_t copy_start = xplat_monotonic_ns();
        try {
            pose_snapshot_post();
        } catch (const std::exception& e) {
            copies_failed("pose post", e.what());
        }
        const uint64_t pose_done = xplat_monotonic_ns();
        try {
            object_snapshot_post();
        } catch (const std::exception& e) {
            copies_failed("object post", e.what());
        }
        const uint64_t object_done = xplat_monotonic_ns();
        snapshot_gate_end();
        g.counts.pose_post_ns += pose_done - copy_start;
        g.counts.object_post_ns += object_done - pose_done;
        g.counts.copy_ns += xplat_monotonic_ns() - copy_start;
    }
    if (g.tick_slot) {
        // Wait for the draw's read of game+0x94 (and everything the tail reads before the hook): the update that follows may write it.
        const uint64_t wait_start = xplat_monotonic_ns();
        if (!xplat_semaphore_wait_timeout_ns(g.read_sem, 2000000000ull)) ++g.counts.read_timeouts;
        g.counts.read_wait_ns += xplat_monotonic_ns() - wait_start;
    }
    g.last_exit_ns = xplat_monotonic_ns();
}

// 0x00013F1C (see draw_overlap.h).
void present_decision_override(Cpu& c) {
    if (xmem::thread_tag() != xmem::kDrawThreadTag) {
        g.present_decision(c);
        return;
    }
    // CMP [ESI+0x74],EBX against the value the update left, captured at the post; POP EDI; JNE 0x00013F5C.
    const bool skip = g.job.skip_present != c.ebx;
    c.edi = pop(c);
    if (!skip) {
        // MOV EAX,[0x00251D6C]; MOV ECX,[EAX]; PUSH EAX; CALL [ECX+0xB8] (the wrapper's Present, RET 4).
        c.eax = load32(g.addresses.wrapper_pointer);
        c.ecx = load32(c.eax);
        push(c, c.eax);
        const uint32_t target = load32(c.ecx + 0xB8);
        push(c, g.addresses.present_decision + 0x14);
        game::recomp::call_indirect_at_site(c, target);
    }
    (*g.end_slot)(c);   // JMP 0x00013F5C, through its slot as the translation's tail call
}

// A stdcall into guest code from a native body: the arguments in call order, a return address, the call (the translation, an override
// or an XDK replacement at the target), which pops the arguments and the return address.
void stdcall(Cpu& c, uint32_t target, std::initializer_list<uint32_t> arguments) {
    for (const uint32_t* it = arguments.end(); it != arguments.begin();) push(c, *--it);
    push(c, kHostReturnAddress);
    game::recomp::call_indirect_at_site(c, target);
}
uint32_t device_method(uint32_t device, uint32_t offset) {
    return load32(load32(device) + offset);
}

// 0x00013930 (the scene draw, thiscall ECX = the game object, plain RET) on the draw thread, instruction for instruction (the original's
// listing, 0x00013930..0x00013A75) except that the skip flag test at 0x00013A24 (MOV EAX,[EDI+0x74]) uses the flag the job was posted
// with. Registers: the original pushes ESI and EDI and pops them; nothing else is kept. Elsewhere it runs the translation.
void scene_draw_override(Cpu& c) {
    if (xmem::thread_tag() != xmem::kDrawThreadTag) {
        g.scene_draw(c);
        return;
    }
    const OverlapAddresses& a = g.addresses;
    const uint32_t game = c.ecx, saved_esi = c.esi, saved_edi = c.edi;
    const uint32_t device = load32(a.wrapper_pointer);
    // SUB ESP,0x10: two QueryPerformanceCounter results, the first in the upper eight bytes (LEA EAX,[ESP+0x10] after two pushes).
    c.esp -= 0x10;
    const uint32_t second = c.esp, first = c.esp + 8;
    stdcall(c, a.clock_read, {first});
    stdcall(c, device_method(device, 0xA8), {device, 0xFFFFFFFFu});
    store32(a.d3d_last_stream, 0xFFFFFFFFu);
    stdcall(c, device_method(device, 0x60), {device, load32(game + 0x34)});
    stdcall(c, device_method(device, 0x78), {device, 0});
    stdcall(c, device_method(device, 0x64), {device, 0xFFFFFFFFu});
    for (uint32_t i = 0; i < 4; ++i) {
        store32(a.d3d_stream_array + 4 * i, 0xFFFFFFFFu);
        stdcall(c, device_method(device, 0x144), {device, i, 0xFFFFFFFFu});
    }
    stdcall(c, device_method(device, 0x124), {device, 0});
    store32(a.state_flag_a, 0);
    stdcall(c, device_method(device, 0x110), {device, 0});
    store32(a.state_flag_b, 0);
    stdcall(c, device_method(device, 0x14C), {device, 0, 0});
    stdcall(c, device_method(device, 0x14C), {device, 1, 1});
    stdcall(c, device_method(device, 0x14C), {device, 2, 2});
    stdcall(c, device_method(device, 0x14C), {device, 3, 3});
    if (g.job.skip_present == 0) {   // 0x00013A24: the flag of the tick that is drawn
        push(c, kHostReturnAddress);
        c.ecx = game;
        game::recomp::call_indirect_at_site(c, a.scene_body);
    }
    stdcall(c, device_method(device, 0x2C), {device, game + 0x7C});
    stdcall(c, a.clock_read, {second});
    // PUSH B.hi, A.lo, A.hi, B.lo ... as 0x00013A4B..0x00013A66 order them: the arguments, first to last, are game+0x87C0, A.lo, A.hi,
    // B.lo, B.hi (the last pushed is the first argument).
    c.ecx = a.frame_timing_object;
    stdcall(c, a.frame_timing, {game + 0x87C0, load32(first), load32(first + 4), load32(second), load32(second + 4)});
    c.esp += 0x10;
    c.esi = saved_esi;
    c.edi = saved_edi;
    c.esp += 4;   // RET
    c.returns_float = 0;
}

// 0x00013F5C (see draw_overlap.h).
void end_override(Cpu& c) {
    if (xmem::thread_tag() != xmem::kDrawThreadTag) {
        g.end(c);
        return;
    }
    // The game thread made the increments when it posted the job: only POP ESI; POP EBP; POP EBX; RET remain.
    c.esi = pop(c);
    c.ebp = pop(c);
    c.ebx = pop(c);
    c.esp += 4;
    c.returns_float = 0;
}

}  // namespace

void draw_part2_gate() {
    if (xmem::thread_tag() != xmem::kDrawThreadTag) return;
    if (!g.gate_reached) {
        g.gate_reached = true;
        ++g.counts.part2_gates;
        g.counts.part1_ns += xplat_monotonic_ns() - g.job_start_ns;
        int expected = 0;
        if (g.gate.compare_exchange_strong(expected, 1)) {
            const uint64_t start = xplat_monotonic_ns();
            wait_for(g.gate_sem);   // the joiner posts once, after it set the gate to 2
            g.counts.part2_wait_ns += xplat_monotonic_ns() - start;
            ++g.counts.part2_waits;
        }   // else the joiner got there first (the gate is 2)
        g.gate_pass_ns = xplat_monotonic_ns();
        if (g.model_part2_ns) xplat_sleep_ns(g.model_part2_ns);   // the emitters, the later passes and Present
    }
    page_census_mark_draw_thread(false);   // from here nothing runs beside the draw: not the census's concurrency
}

namespace {

const DispatchEntry* find_entry(uint32_t address) {
    size_t count = 0;
    const DispatchEntry* entries = game::recomp::dispatch_entries(&count);
    for (size_t i = 0; i < count; ++i)
        if (entries[i].address == address) return &entries[i];
    return nullptr;
}

// The tail and the Present decision end in tail calls into the next split entry, so the translator gives them no RET
// of their own (kRetUnknown); the end pops nothing but the return address (a bare RET). Either way the entry pops no
// argument bytes, which is what the overrides assume.
const DispatchEntry* usable_entry(uint32_t address, bool tail_calls, std::string& error) {
    const DispatchEntry* entry = find_entry(address);
    const bool pops_nothing =
        entry && (entry->ret_bytes == 0 || (tail_calls && entry->ret_bytes == game::recomp::kRetUnknown));
    if (!entry || !entry->slot || !*entry->slot || !pops_nothing) {
        char text[200];
        std::snprintf(text, sizeof text, "native draw overlap requires the translation of 0x%08X with a slot and %s",
                      unsigned(address), tail_calls ? "a bare RET or none of its own" : "a bare RET");
        error = text;
        return nullptr;
    }
    return entry;
}

}  // namespace

const char* describe(JoinReason reason) {
    switch (reason) {
        case JoinReason::Turn: return "turn";
        case JoinReason::Delete: return "delete";
        case JoinReason::Direct3D: return "d3d";
        case JoinReason::Scratch: return "scratch";
        case JoinReason::RunList: return "run list";
        case JoinReason::Exit: return "exit";
        case JoinReason::Boundary: return "boundary";
        case JoinReason::Count: break;
    }
    return "?";
}

bool install_draw_overlap(const OverlapAddresses& addresses, const OverlapHooks& hooks, std::string& error) {
    error.clear();
    // Every entry is checked before any slot changes.
    const DispatchEntry* tail = usable_entry(addresses.tail, true, error);
    if (!tail) return false;
    const DispatchEntry* decision = usable_entry(addresses.present_decision, true, error);
    if (!decision) return false;
    const DispatchEntry* end = usable_entry(addresses.end, false, error);
    if (!end) return false;
    g.addresses = addresses;
    g.hooks = hooks;
    // Developer model for the PC (the null renderer draws in no time): JSRF_OVERLAP_SLOW=<part1 ms>:<part2 ms> makes each job spend
    // that long before its emitter gate and after it, as the Vita's heavy scene does (about 36 and 3 ms). Off when unset.
    std::string slow;
#if defined(_WIN32)
    {
        char* value = nullptr;
        size_t length = 0;
        if (_dupenv_s(&value, &length, "JSRF_OVERLAP_SLOW") == 0 && value) slow = value;
        std::free(value);
    }
#else
    if (const char* value = std::getenv("JSRF_OVERLAP_SLOW")) slow = value;
#endif
    const size_t colon = slow.find(':');
    if (colon != std::string::npos) {
        g.model_part1_ns = std::strtoull(slow.c_str(), nullptr, 10) * 1000000ull;
        g.model_part2_ns = std::strtoull(slow.c_str() + colon + 1, nullptr, 10) * 1000000ull;
    }
    g.tail = *tail->slot;
    g.present_decision = *decision->slot;
    g.end = *end->slot;
    g.end_slot = end->slot;
    const DispatchEntry* scene = addresses.scene_draw ? find_entry(addresses.scene_draw) : nullptr;
    if (addresses.scene_draw && (!scene || !scene->slot || !*scene->slot || scene->ret_bytes != 0)) {
        error = "native draw overlap requires the translation of the scene draw with a slot and a bare RET";
        return false;
    }
    if (scene) g.scene_draw = *scene->slot;
    const DispatchEntry* marker = addresses.tick_marker ? find_entry(addresses.tick_marker) : nullptr;
    if (addresses.tick_marker && (!marker || !marker->slot || !*marker->slot)) {
        error = "native draw overlap requires a slot for the draw tick hook";
        return false;
    }
    if (marker) g.tick_slot = *marker->slot;
    const DispatchEntry* viewport = addresses.viewport_draw ? find_entry(addresses.viewport_draw) : nullptr;
    const DispatchEntry* setter = addresses.viewport_draw ? find_entry(addresses.viewport_flag_setter) : nullptr;
    if (addresses.viewport_draw && (!viewport || !viewport->slot || !*viewport->slot || !setter || !setter->slot || !*setter->slot)) {
        error = "native draw overlap requires slots for the viewport pass and its flag setter";
        return false;
    }
    if (viewport) {
        g.viewport_original = *viewport->slot;
        g.flag_setter_original = *setter->slot;
    }
    g.posted = xplat_semaphore_create(0);
    g.done = xplat_semaphore_create(0);
    g.started = xplat_semaphore_create(0);
    g.exited = xplat_semaphore_create(0);
    g.gate_sem = xplat_semaphore_create(0);
    g.read_sem = xplat_semaphore_create(0);
    if (!install_snapshot_gate()) {
        error = "native draw overlap: no snapshot gate";
        return false;
    }
    if (!g.posted || !g.done || !g.started || !g.exited) {
        error = "native draw overlap: no semaphores";
        return false;
    }
    if (!override_with_function(addresses.tail, &tail_override) ||
        !override_with_function(addresses.present_decision, &present_decision_override) ||
        !override_with_function(addresses.end, &end_override) ||
        (scene && !override_with_function(addresses.scene_draw, &scene_draw_override)) ||
        (marker && !override_with_function(addresses.tick_marker, &tick_marker_override)) ||
        (viewport && (!override_with_function(addresses.viewport_draw, &viewport_override) ||
                      !override_with_function(addresses.viewport_flag_setter, &flag_setter_override)))) {
        error = "native draw overlap: no writable translated slot";
        return false;
    }
    install_deferred_free();
    // The draw walks the run lists, so the update joins it before changing one (game::task's schedule and unschedule):
    // a task linked while the draw walks the list may not have the fields its draw reads yet.
    game::task::set_run_list_hook([] { join_draw_job(JoinReason::RunList); });
    return true;
}

static void merge_reverse_class(size_t index, bool at_gate);

bool join_draw_job(JoinReason reason) {
    if (!g.game || xkrnl::current_thread_identity() != g.game) return false;
    // A tick boundary: the update is idle, so the draw's stores may reach the live objects now. A join anywhere else (a run list change, a
    // Direct3D entry, a scratch user, a deletion) is in the middle of the update: a merge there would change an object's words between
    // two of its methods (the H class's flags between its update and its late update: the PC's idle title died of it, torn flags took a
    // branch that reads +0x160 as a list head, spec M19-D12), so the merge waits for the next boundary.
    const bool boundary = reason == JoinReason::Turn || reason == JoinReason::Boundary || reason == JoinReason::Exit;
    if (!g.open.load(std::memory_order_relaxed)) {
        if (boundary && g.merge_pending) {
            g.merge_pending = false;
            try {
                object_snapshot_merge();
            } catch (const std::exception& e) {
                copies_failed("merge", e.what());
            }
        }
        return true;
    }
    const uint64_t start = xplat_monotonic_ns();
    // The update stops here, so what the draw does from its gate on overlaps nothing: release it, then wait for the job.
    if (g.gate.exchange(2) == 1) xplat_semaphore_post(g.gate_sem);
    wait_for(g.done);
    const uint64_t epilogue_start = xplat_monotonic_ns();
    g.open.store(false, std::memory_order_relaxed);
    page_census_job_joined();
    // The game thread's matrix stack back to the real one, which it uses again from here.
    if (!game::matrix::copy_thread_stack(g.block, g.addresses.matrix_globals, game::matrix::kGameStackDepth)) {
        ++g.counts.matrix_copy_refusals;
    }
    xmem::set_thread_tag(0);
    if (g.hooks.front_to_game) g.hooks.front_to_game();
    const uint64_t merge_start = xplat_monotonic_ns();
    if (boundary) {
        try {
            object_snapshot_merge();
        } catch (const std::exception& e) {
            copies_failed("merge", e.what());
        }
    } else {
        g.merge_pending = true;
        // No method of a class has run in this tick yet: its objects may take the draw's values now, as at the gate.
        for (size_t i = 0; i < g.class_count; ++i) merge_reverse_class(i, false);
    }
    // (Spec M19-D8: the draw's stores into its copies are merged before the update's next stores are overwritten.)
    g.counts.merge_ns += xplat_monotonic_ns() - merge_start;
    make_kept_calls();
    g.counts.deferred_frees += flush_deferred_frees();
    ++g.counts.joins[size_t(reason)];
    g.counts.epilogue_ns += xplat_monotonic_ns() - epilogue_start;
    g.counts.waited_ns[size_t(reason)] += xplat_monotonic_ns() - start;
    g.counts.since_post_ns[size_t(reason)] += start - g.post_ns;
    return true;
}

bool install_deferred_calls(const DeferredCall* calls, size_t count, std::string& error) {
    error.clear();
    for (size_t k = 0; k < count; ++k) {
        const DispatchEntry* entry = find_entry(calls[k].address);
        if (!entry || !entry->slot || !*entry->slot || calls[k].argument_dwords > kMaxArguments ||
            g.deferred_used == kMaxDeferred) {
            char text[160];
            std::snprintf(text, sizeof text, "native draw overlap cannot keep the calls of 0x%08X",
                          unsigned(calls[k].address));
            error = text;
            return false;
        }
        const size_t i = g.deferred_used++;
        g.deferred[i] = *entry->slot;   // the XDK replacement's bridge
        g.deferred_arguments[i] = calls[k].argument_dwords;
        if (!override_with_function(calls[k].address, kDeferredWrappers[i])) {
            error = "native draw overlap: no writable translated slot";
            return false;
        }
    }
    return true;
}

OverlapCounts overlap_counts() {
    return g.counts;
}

std::string overlap_state_line() {
    // Read from the render thread while the game and draw threads run: the atomics are read as such, the counts are plain 64-bit
    // words whose torn reads are harmless in a log line, and nothing here takes a lock the others could hold.
    char text[480];
    const OverlapCounts& n = g.counts;
    const int length = std::snprintf(
        text, sizeof text,
        "overlap: open=%d finished=%d gate=%d gate_reached=%d passes_started=%08X; jobs=%llu skipped=%llu inline=%llu ticks=%llu; "
        "joins turn=%llu d3d=%llu scratch=%llu run-list=%llu boundary=%llu; reverse waits=%llu timeouts=%llu; read timeouts=%llu; "
        "last job %.1f ms",
        g.open.load() ? 1 : 0, g.finished.load() ? 1 : 0, g.gate.load(), g.gate_reached ? 1 : 0, unsigned(g.passes_started.load()),
        static_cast<unsigned long long>(n.jobs), static_cast<unsigned long long>(n.skipped_draws),
        static_cast<unsigned long long>(n.inline_tails), static_cast<unsigned long long>(n.ticks),
        static_cast<unsigned long long>(n.joins[size_t(JoinReason::Turn)]), static_cast<unsigned long long>(n.joins[size_t(JoinReason::Direct3D)]),
        static_cast<unsigned long long>(n.joins[size_t(JoinReason::Scratch)]), static_cast<unsigned long long>(n.joins[size_t(JoinReason::RunList)]),
        static_cast<unsigned long long>(n.joins[size_t(JoinReason::Boundary)]), static_cast<unsigned long long>(n.reverse_waits),
        static_cast<unsigned long long>(n.reverse_timeouts), static_cast<unsigned long long>(n.read_timeouts),
        double(g.job_ns[0].load()) / 1e6);
    return std::string(text, length > 0 ? size_t(length) : 0);
}

void stop_draw_overlap() {
    join_draw_job(JoinReason::Exit);
    if (g.block) {
        g.stopping = true;
        xplat_semaphore_post(g.posted);
        wait_for(g.exited);
    }
    remove_snapshot_gate();
    uninstall_deferred_free();
    game::task::set_run_list_hook(nullptr);
    xkrnl::set_draw_start_routine(0);
    game::matrix::g_copy_stack_globals = 0;
    xmem::set_thread_tag(0);
    for (xplat_semaphore* s : {g.posted, g.done, g.started, g.exited, g.gate_sem, g.read_sem})
        if (s) xplat_semaphore_destroy(s);
    g.~Overlap();
    new (&g) Overlap();
}

}  // namespace native

namespace native {

// Spec M19-D10, D13 (reverse_classes.h). The classes whose update methods read what their draw writes: the game thread waits, before the
// class's first method of the tick, until the draw has begun a pass after the class's own, or finished the job, and merges a copied class's
// entries there, once for a job. In serial the update of tick N+1 sees the whole draw of tick N; beside the draw it saw the H flags half
// written (the PC census, tracked build: the late update's two loads fell between the draw's two stores in 487 of 2,387 ticks, and the
// branch it then took reads +0x160 as a list head) and the E records unwritten (11 of 501 windows of the hub route), and with the draw on
// copies it saw the words as they stood before the draw until the join. The update has the slack: it ends ahead of the draw.
static void merge_reverse_class(size_t index, bool at_gate) {
    const ReverseClass& cls = g.classes[index];
    if (!cls.vtable || g.class_merged[index] || (!at_gate && g.class_started[index])) return;
    g.class_merged[index] = true;
    try {
        object_snapshot_merge_class(cls.vtable);
    } catch (const std::exception& e) {
        copies_failed("merge", e.what());
    }
}

void reverse_gate_wait(uint32_t method) {
    if (xmem::thread_tag() == xmem::kDrawThreadTag) return;
    size_t index = g.class_count;
    for (size_t i = 0; i < g.class_count; ++i)
        if (g.classes[i].update == method || g.classes[i].late_update == method) index = i;
    if (index == g.class_count) return;
    g.class_started[index] = true;
    if (!g.open.load(std::memory_order_relaxed)) return;
    const ReverseClass& cls = g.classes[index];
    const uint32_t wanted = passes_after(cls.draw_pass);
    // Spec M19-D17: a class whose visibility calls the draw made early is released by them, unless this is a late update that rewrites
    // what the pass's rendering call reads live (G's cloth step).
    const uint32_t early = cls.visibility.draw && !(method == cls.late_update && cls.visibility.late_waits) ? 1u << index : 0u;
    const auto open_now = [&] {
        return (g.passes_started.load(std::memory_order_acquire) & wanted) != 0 ||
               (g.visibility_published.load(std::memory_order_acquire) & early) != 0;
    };
    ++g.counts.reverse_calls;
    if (open_now()) {
        if (early && !(g.passes_started.load(std::memory_order_acquire) & wanted)) ++g.counts.class_early[index];
        merge_reverse_class(index, true);
        return;
    }
    const uint64_t start = xplat_monotonic_ns();
    ++g.counts.reverse_waits;
    while (!open_now()) {
        if (xplat_monotonic_ns() - start > 2000000000ull) {   // never a hang: a draw that waits for the game thread would otherwise deadlock
            ++g.counts.reverse_timeouts;
            break;
        }
        xplat_sleep_ns(20000);
    }
    const uint64_t released = xplat_monotonic_ns();
    g.counts.reverse_wait_ns += released - start;
    ++g.counts.class_waits[index];
    g.counts.class_wait_ns[index] += released - start;
    g.last_gate_release_ns = released;
    merge_reverse_class(index, true);
}

// A gated method's slot (install_reverse_gates): the gate, then what the slot held.
template <size_t I>
void gate_wrapper(Cpu& c) {
    reverse_gate_wait(g.gate_methods[I]);
    g.gate_originals[I](c);
}
template <size_t... I>
constexpr std::array<Function, sizeof...(I)> make_gate_wrappers(std::index_sequence<I...>) {
    return {&gate_wrapper<I>...};
}
constexpr auto kGateWrappers = make_gate_wrappers(std::make_index_sequence<Overlap::kMaxGated>{});

size_t install_reverse_gates(const ReverseClass* classes, size_t count) {
    if (count > kReverseClassCount) return 0;
    g.classes = classes;
    g.class_count = count;
    for (size_t k = 0; k < count; ++k) {
        for (uint32_t method : {classes[k].update, classes[k].late_update}) {
            const DispatchEntry* entry = find_entry(method);
            if (!entry || !entry->slot || !*entry->slot || g.gate_used == Overlap::kMaxGated) continue;
            const size_t i = g.gate_used;
            g.gate_methods[i] = method;
            g.gate_originals[i] = *entry->slot;
            if (override_with_function(method, kGateWrappers[i])) ++g.gate_used;
        }
    }
    return g.gate_used;
}

void draw_visibility_published(uint32_t classes) {
    if (xmem::thread_tag() != xmem::kDrawThreadTag) return;
    g.visibility_published.fetch_or(classes, std::memory_order_release);
}

void draw_pass_start(uint32_t pass) {
    // The walk order is 0x4, 0x8, 0x10, 0x20, 0x4000, 0x40, 0x80, 0x100, 0x200, 0x8000, 0x400, 0x800, 0x1000, 0x2000, 0x20000.
    if (xmem::thread_tag() != xmem::kDrawThreadTag) return;
    const uint32_t before = g.passes_started.fetch_or(pass, std::memory_order_release);
    // The pass's first start in this job: when it began after the job's (the draw thread's own counts, as part2_ns).
    const size_t index = draw_pass_index(pass);
    if (index < kDrawPassCount && !(before & pass)) {
        ++g.counts.pass_starts[index];
        g.counts.pass_start_ns[index] += xplat_monotonic_ns() - g.job_start_ns;
    }
}

}  // namespace native
