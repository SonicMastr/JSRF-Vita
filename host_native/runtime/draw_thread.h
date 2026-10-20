#pragma once
// Spec M19 (the pipelined draw): the serial draw thread. A draw job is the frame turn 0x00013A80's tail, everything after
// the update (the split entry 0x00013B24, spec M19-D2's amendment: MID, DRAW, POST, Present and pacing mode 1), which
// stage 3 moves off the game thread. In serial mode a host worker runs each job while the game thread waits, so the
// job plumbing is proven before anything overlaps:
//   - the worker impersonates the caller's Xbox thread (xkrnl::impersonate): the same thread context, KPCR, TLS and
//     run-token slot, and nothing allocated, because it binds before its first kernel call;
//   - it loads its own thread_cpu() with the caller's whole Cpu (registers, ESP on the caller's guest stack, fs: bases,
//     x87 and SSE state), runs the translation there, and copies the Cpu back, so guest code and the host code it
//     calls (call_guest, the adapters) see one thread, as on the game thread;
//   - the job's hooks (the boot's: xd3d8's take_front and restore_front) run on the worker around it, because the D3D
//     front checks the thread that enters it and the runtime depends on no D3D library (AGENTS, dependency direction).
// Nothing guest-visible changes, so --draw-thread serial leaves the hash logs --draw-thread off leaves.
#include <game/recomp/cpu.h>
#include <game/recomp/runtime.h>

#include <cstdint>
#include <string>

namespace native {

enum class DrawThreadMode : uint8_t { Off, Serial };

// The turn's tail (spec M19-D2's amendment; checked by disassembly 2026-10-20): reached by falling through from the
// CALL of the update at 0x00013B1F, it ends through the split entries 0x00013F1C and 0x00013F5C, whose bare RET is the
// turn's. So its translation has no RET of its own (kRetUnknown) and pops no argument bytes. The loop 0x00013F80 that
// calls the turn reads nothing the turn returns.
constexpr uint32_t kTurnTail = 0x00013B24;

// Run on the worker around each job, impersonating already (begin) and still (end).
struct DrawJobHooks {
    void (*begin)() = nullptr;
    void (*end)() = nullptr;
};

// Starts the worker with `host_stack_bytes` of host stack: a guest thread's (the translation's C++ frames run there).
// False, with `error`, when it cannot start. Tests start and stop it themselves.
bool start_draw_worker(uint32_t host_stack_bytes, const DrawJobHooks& hooks, std::string& error);
void stop_draw_worker();
// Runs `function` on the worker as the calling guest thread while the caller waits, and leaves `c` as the function
// left it. The caller must be an Xbox thread of the kernel, and `c` its thread_cpu().
void run_on_draw_worker(game::recomp::Cpu& c, game::recomp::Function function);
// Jobs run so far.
uint64_t draw_jobs();

// Serial mode: overrides the turn's tail with run_on_draw_worker over its translation. `installed` when it is; false
// with `error` when the translation lacks it with a slot and no RET of its own or a bare one, or another override owns
// it, or the worker is not started.
bool install_draw_thread(DrawThreadMode mode, bool& installed, std::string& error);

}  // namespace native
