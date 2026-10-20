#pragma once
// Spec M19 (the pipelined draw), stage 1: the serial draw thread. A draw job is the game's draw phase, DRAW
// (0x00013930), or the device wrapper's Present (0x0014D090), the two calls of the frame turn 0x00013A80 that stage 3
// moves off the game thread. In serial mode a host worker runs each job while the game thread waits, so the job
// plumbing is proven before anything overlaps:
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

// The frame turn's two calls a job runs (spec M19, "The frame"; checked by disassembly 2026-10-20):
//   DRAW, called at 0x00013D79 with ECX = game: thiscall with no stack argument, bare RET; nothing reads its EAX.
//   The device wrapper's Present, slot 0xB8, called at 0x00013F2A and 0x00013F56: one stack argument (the wrapper),
//   RET 4, EAX 0.
constexpr uint32_t kDrawPhase = 0x00013930;
constexpr uint32_t kDrawPhaseRetBytes = 0;
constexpr uint32_t kWrapperPresent = 0x0014D090;
constexpr uint32_t kWrapperPresentRetBytes = 4;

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

// Serial mode: overrides DRAW and the wrapper's Present with run_on_draw_worker over their translations. `installed`
// when both are; false with `error` when the translation lacks either with a slot and the original's RET n, or another
// override owns one, or the worker is not started.
bool install_draw_thread(DrawThreadMode mode, bool& installed, std::string& error);

}  // namespace native
