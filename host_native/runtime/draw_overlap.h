#pragma once
// Spec M19-D2's amendment and M19-D5: --draw-thread overlap. The frame turn 0x00013A80's tail (the split entry
// 0x00013B24: MID, DRAW, POST and Present) runs on a draw thread of its own while the game thread goes on to the next
// turn's input and update.
//
// At 0x00013B24, on the game thread (the tail's override):
//   1. it joins the open job, if any (the previous tail), and frees what the update freed meanwhile (deferred_free.h);
//   2. with pacing mode 1 (game+0x94 != 0: the loading waits), or when the draw thread or the matrix stack's copy
//      cannot be had, it runs this tail itself, as the translation would;
//   3. otherwise it captures game+0x74 (the update's "skip Present", which the tail must read but the next turn's PRE
//      clears at 0x00013B1C), copies the matrix stack to its own copy (game::matrix::copy_thread_stack), which it uses
//      until the join (xmem::kMatrixCopyTag: the draw keeps the real stack, whose cell variable the render library
//      caches), and posts the tail with the registers and the frame's four dwords (the saved ESI, EBP and EBX, and the
//      return address into 0x00013F80);
//      (Spec M19-D5, --overlap-skip-draw: before step 1, when a job is open, pacing mode is 0 and the catch-up policy asks
//      to leave this tick unpresented, the tick's draw is skipped: no join, no post, no matrix copy; only step 4 runs.
//      The open job goes on, the front stays the draw thread's, and the kept state calls and deferred frees of this
//      tick join the open job's at its join.)
//   4. it does the turn's end itself (0x00013F5C..0x00013F79): game+0x87E0 and +0x87E4 incremented, so the next
//      update reads them as after the inline tail (eight functions read +0x87E4); ESI, EBP and EBX popped from the
//      frame; RET. The loop 0x00013F80 reads nothing the turn returns.
// On the draw thread the tail runs on the thread's own guest stack, with the frame copied to its top. The Present
// decision (0x00013F1C: CMP [ESI+0x74],EBX; POP EDI; JNE 0x00013F5C; MOV EAX,[0x00251D6C]; MOV ECX,[EAX]; PUSH EAX;
// CALL [ECX+0xB8]; JMP 0x00013F5C) reads the captured value, and the end (0x00013F5C) only pops: the game thread made
// the increments. Off the draw thread both run what their slots held.
//
// The draw thread is a guest thread of its own (PsCreateSystemThreadEx with a host routine as its start, created at
// the first post), so it has its own KTHREAD, KPCR, TIB, last error and TLS area; no game code reads another thread's
// TLS (symbols/fs_accesses.csv: only XAPI reads the KPCR). The kernel places it as HostThreadRole::Draw. Only the game
// thread writes the D3D front's owner (the hooks below): to the draw thread before a post and back after the join, so
// the entry check never reads a half-written owner while the draw runs.
//
// Spec M19-D8, the gate's condition is "the update is not running": a skipped tick's tail is a tick boundary, so when the draw is
// parked at its gate (or has finished) the game thread joins the open job there (JoinReason::Boundary: it releases the gate and
// waits for the tail, about 3 ms, at most once a job) and carries on; a job holds no more ticks than part 1 of its draw takes.
//
// Joins come from the game thread only: at the next tail, before a run list changes, and through join_draw_job from
// the boot's hooks (a task deletion, a scratch user, a D3D entry). The draw thread never waits for the game thread, so no join can deadlock.
#include <game/recomp/cpu.h>

#include "reverse_classes.h"

#include <cstddef>
#include <cstdint>
#include <string>

namespace native {

// Where the overlap's three overrides go and what they read (the game's; the tests point them at fixture slots).
struct OverlapAddresses {
    uint32_t tail = 0x00013B24;              // the turn's tail (split entry)
    uint32_t present_decision = 0x00013F1C;  // its Present decision (split entry); its CALL returns to +0x14
    uint32_t end = 0x00013F5C;               // its end (split entry)
    uint32_t wrapper_pointer = 0x00251D6C;   // the device wrapper's address; its vtable's +0xB8 is Present
    uint32_t tls_size = 0x0027DCE0;          // the XBE's TLS size, as XAPI's CreateThread passes it (0x00147F53)
    uint32_t matrix_globals = 0x00264BF8;    // the game thread's matrix stack globals (game::matrix::kStackGlobalsBegin)
    // The native scene draw (spec M19-D8; 0 = none): 0x00013930 reads the update's skip flag game+0x74 after about fourteen Direct3D
    // calls, which the next turn's PRE (0x00013B1C) has long cleared; on the draw thread the native version takes the flag the job
    // was posted with. Its other addresses are the ones the original uses.
    uint32_t scene_draw = 0x00013930;           // thiscall void(game), plain RET
    uint32_t scene_body = 0x000131F0;           // thiscall void(game): the scene draw it makes when the flag is clear
    uint32_t clock_read = 0x00145560;           // stdcall QueryPerformanceCounter(&int64)
    uint32_t frame_timing = 0x0006E910;         // thiscall (ECX the object below) with five stack dwords, RET 0x14
    uint32_t frame_timing_object = 0x0020CC48;
    uint32_t d3d_last_stream = 0x00251D88;      // a dword the draw sets to -1
    uint32_t d3d_stream_array = 0x00251D54;     // four dwords it sets to -1
    uint32_t state_flag_a = 0x001FA1D0;         // dwords it sets to 0
    uint32_t state_flag_b = 0x00251D80;
    // The tail's first instruction reads game+0x94 (the pacing mode) on the draw thread and the next update may write it (0x000127B0):
    // the draw's call of the draw tick hook, 0x00013B33's target, comes right after that read, so the game thread waits after a post
    // until the draw thread has made it (spec M19-D8). 0 = no marker (the tests).
    uint32_t tick_marker = 0x0015FA20;
    // The game object's message word +0x78: 0x000129B0 sets it to 1 (a virtual method), the update's start clears it, the game thread never
    // reads it, and the viewport pass 0x00012C80 reads it on the draw thread. The draw of a tick wants the value its tick ended with, which
    // the next update's clear has usually overwritten by the time the draw gets there (3 of 212 windows of the heavy flyover). On the draw
    // thread the wrapper of 0x00012C80 stores the job's value into the word for the call and puts the word back after it (spec M19-D8).
    // 0 = off (the tests).
    uint32_t viewport_draw = 0x00012C80;
    uint32_t viewport_flag_setter = 0x000129B0;
    uint32_t viewport_flag_offset = 0x78;
};

// The D3D front's handoff, which the boot supplies (the runtime depends on no D3D library).
struct OverlapHooks {
    void (*draw_thread_started)() = nullptr;   // on the draw thread, once, before its first job
    void (*front_to_draw)() = nullptr;         // on the game thread, before each post
    void (*front_to_game)() = nullptr;         // on the game thread, after each join
    // Spec M19-D5, --overlap-skip-draw: on the game thread at the tail of every pacing-mode-0 tick, before any join:
    // counts the tick and answers whether the catch-up policy asks to leave it unpresented (the hook at 0x00013B33 runs
    // only inside a posted tail, on the draw thread). Null (the default) never skips a draw.
    bool (*skip_draw_asked)() = nullptr;
    // Spec M19-D8, adaptive ticks: with a non-zero budget (the frame's, ns; the boot passes two vblank periods) a tick the policy
    // asks to skip is skipped only when one more tick fits in the frame: now + the tick's measured cost + the last job's tail
    // is not past the open job's post + the budget, and the last two jobs each took no longer than the budget (a draw that alone fills
    // the frame is slowed by a tick beside it: the heavy scene runs one tick a frame). Otherwise the tick joins the open job and posts its own draw, so the logic
    // yields to the frame rate (one tick in a heavy frame, two in a light one). 0 (the default): every asked tick is skipped.
    uint64_t frame_budget_ns = 0;
    // Reports an error of the copies (an exception in a post or a merge, which then stop for the rest of the run: the draw reads the live
    // objects as the gate-only overlap does). On the game thread. Null: not reported.
    void (*report)(const char* message) = nullptr;
};

enum class JoinReason : uint8_t { Turn, Delete, Direct3D, Scratch, RunList, Exit, Boundary, Count };
const char* describe(JoinReason reason);

struct OverlapCounts {
    uint64_t jobs = 0;           // tails the draw thread ran
    uint64_t skipped_draws = 0;  // ticks whose draw was skipped (spec M19-D5): no join, no post
    uint64_t inline_tails = 0;   // tails the game thread ran itself (pacing mode 1, or no draw thread)
    uint64_t ticks = 0;          // pacing-mode-0 tails seen (drawn or skipped): the logic ticks
    uint64_t not_fitting = 0;    // ticks the policy asked to skip that did not fit the frame (they joined and posted)
    uint64_t deferred_frees = 0;
    uint64_t deferred_calls = 0;
    // Joins whose copy of the game thread's matrix stack back to the real one was refused (its stack was swapped for
    // another by restore_stack meanwhile; the real stack then stays as the draw left it). Expected 0.
    uint64_t matrix_copy_refusals = 0;   // state calls the game thread made while a job was open, made at the join
    uint64_t joins[size_t(JoinReason::Count)] = {};       // joins that waited for an open job, by reason
    uint64_t waited_ns[size_t(JoinReason::Count)] = {};   // and the time they waited
    uint64_t part2_gates = 0;     // jobs whose draw reached an emitter draw (they stopped there until the update was idle)
    uint64_t part2_waits = 0;     // of them, the ones that had to wait for it
    uint64_t part2_wait_ns = 0;   // and the time the draw thread waited
    uint64_t part1_ns = 0;        // summed over the jobs that reached the gate: the draw's run up to it (beside the update)
    uint64_t part2_ns = 0;        // and from it to the job's end (the emitters, the passes after them, Present: beside nothing)
    // Spec M19-D8, where the time between two jobs goes (the draw thread idle): from a job's end to the next job's start, in all and by
    // the game thread's part of it: the join's epilogue (matrix copy back, the front, the merge, the kept calls and frees) and the post's
    // preparation (the matrix copy, the snapshots, the front), and the wait for the draw's first read.
    uint64_t gaps = 0, gap_ns = 0, epilogue_ns = 0, merge_ns = 0, post_prep_ns = 0, read_wait_ns = 0, read_timeouts = 0, copy_ns = 0, pose_post_ns = 0, object_post_ns = 0, viewport_flag_passes = 0;
    // Spec M19-D10: the game thread's waits for the draw to have written what the H class's update methods read.
    uint64_t reverse_calls = 0, reverse_waits = 0, reverse_wait_ns = 0, reverse_timeouts = 0;
    // The same waits by class, in kReverseClasses' order.
    uint64_t class_waits[kReverseClassCount] = {}, class_wait_ns[kReverseClassCount] = {};
    // Spec M19-D17: gate calls let through without a wait by the class's early visibility calls, the draw's pass not yet begun.
    uint64_t class_early[kReverseClassCount] = {};
    // Where a job's time goes, for the gate's cost: each pass's start after the job's start (kDrawPassOrder's order), summed over the jobs
    // that began it, and the jobs' run from start to end. A class's wait ends at the start of the first pass after its own.
    uint64_t pass_starts[kDrawPassCount] = {}, pass_start_ns[kDrawPassCount] = {};
    uint64_t job_runs = 0, job_run_ns = 0;
    // The update's work the draw cannot overlap: from the game thread's last waited gate of a tick to the next post, summed over the
    // posts that followed such a gate (the draw thread is idle from its job's end to that post).
    uint64_t gated_posts = 0, gate_to_post_ns = 0;
    uint64_t since_post_ns[size_t(JoinReason::Count)] = {};   // and, summed, how long after the job was posted each one began (the update's work before it)
};

// Overrides the three entries, each keeping what its slot held, and installs the deferred frees (deferred_free.h) and
// the run lists' join (game::task::set_run_list_hook: the draw walks them).
// False, with `error`, when the translation lacks one with a slot and a bare RET.
bool install_draw_overlap(const OverlapAddresses& addresses, const OverlapHooks& hooks, std::string& error);
// Spec M19-D10, D13, D14: waits (on the game thread, with a job open) before a method of a reverse class (reverse_classes.h) until the draw has
// begun a pass after the class's, and merges a copied class there.
void reverse_gate_wait(uint32_t method);
// Spec M19-D14: wraps each method of `classes` whose translation has a slot, so that the gate runs on every call, whichever walk makes it. The
// game updates through two walks (0x00011070 calls +4, 0x000112A0 calls +0x10, whose slot forwards to +4 for most classes) and ends the tick
// through five (+0x08, +0x14, +0x20, +0x2C, +0x38, the +0x14 one forwarding to +8): a gate in the native walk's call reached only the first
// of each. Returns how many methods were wrapped (a method with no slot is skipped); at most kReverseClassCount classes.
size_t install_reverse_gates(const ReverseClass* classes, size_t count);
// The hook for task_walk_install's set_draw_pass_start_hook.
void draw_pass_start(uint32_t pass);
// Spec M19-D17, on the draw thread: the open job has made the visibility calls (early_visibility.h) of `classes` (bit i: the gated
// table's class i), so their methods' gates open (a late update with VisibilityCall::late_waits still waits for the pass). The viewport
// pass's wrapper calls it after the pre-walk. Off the draw thread: nothing.
void draw_visibility_published(uint32_t classes);
// Spec M19-D4: a state-only D3D call the update makes every frame (SetRenderState_FogColor from the game's fog setter
// 0x001504A0) would join the draw each time. Instead, on the game thread while a job is open, the call's arguments are
// kept and the call returns as its RET n would; at the join, once the front is the game thread's again, each kept call
// is made in order. In serial order such a call falls after draw N and before draw N+1, and so it still does. Each
// function is stdcall, returns nothing the caller reads, and takes `argument_dwords` dwords. The replay runs on a
// scratch stack at the top of the draw thread's guest block, not the game thread's live stack.
struct DeferredCall {
    uint32_t address;
    uint32_t argument_dwords;
};
bool install_deferred_calls(const DeferredCall* calls, size_t count, std::string& error);

// On the game thread: waits for the open job, if any, gives the front back, makes the kept calls and frees what was
// kept, and returns true
// (the D3D front is the caller's then). On any other thread: nothing, and false.
bool join_draw_job(JoinReason reason);
// Spec M19-D8 checkpoint 1b, on the draw thread: called before the first emitter draw of a job. The emitters' simulation
// (0x62F50, the spawns) runs in the update, so no emitter is drawn while the update runs: the draw thread waits here until the
// game thread joins the job (the next tail, or any join), which releases it; the game thread then waits for the rest of the
// job (the emitters, the passes after them, Present), so the rest of the job and the update never overlap. A job with no emitter
// draw never stops. The draw's accesses after the gate are not the census's (nothing runs beside them).
void draw_part2_gate();
OverlapCounts overlap_counts();
// Spec M19-D15 part 2: one line of the overlap's state for the stall watch (host_common/pacing/stall_watch.h): whether a job is open and
// finished, the part-2 gate, the passes the open job's draw has begun, the counts of jobs and joins, the reverse gate's waits and
// timeouts. Safe to call from any thread while the others run; it takes no lock.
std::string overlap_state_line();
// Joins, stops the draw thread and forgets the overlap (the tests, and the exit). The overrides stay until
// clear_overrides.
void stop_draw_overlap();

}  // namespace native
