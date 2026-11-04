#pragma once
// How a native host runs the translated game (spec M14-D6, D7, D8): no x86 code runs, so every call between host code
// and guest code crosses here.
//   - Host code calling guest code (a thread's start routine, a DPC, an APC, the vblank callback): xkrnl's guest-call
//     hook pushes the arguments and a return address on the calling thread's guest stack and runs the translation at
//     the address (call_guest below).
//   - Translated code calling host code (a kernel import through the thunk table, an XDK replacement): the
//     translation's call_external hook finds the address in the externals table and runs its adapter on the thread's
//     registers (xkrnl/adapter.h).
// Each guest thread has one game::recomp::Cpu, its registers, created when the thread first runs guest code: ESP at
// the top of its stack block's guest stack (xkrnl::guest_stack_start) and fs: at its fake KPCR (xkrnl::current_kpcr).
#include <game/recomp/cpu.h>
#include <xkrnl/adapter.h>
#include <xkrnl/kernel.h>
#include <xmem/guest.h>

#include <cstdint>

namespace native {

// The return address the guest-call hook pushes (xkrnl::kGuestCallReturnAddress, as the hybrid host leaves it).
// Translated code returns by C++ return, not by jumping to it, so it is never executed; it only fills the slot the
// callee's RET pops, and a value no code address can be shows up plainly in a stack dump.
constexpr uint32_t kHostReturnAddress = xkrnl::kGuestCallReturnAddress;

struct Options {
    // RDTSC in translated code (spec M13-D12): the virtual clock in deterministic mode, host time otherwise.
    uint64_t (*timestamp)() = nullptr;
};

// Installs the hooks: xkrnl's guest caller and the translation's call_external and timestamp. Call once, before the
// kernel starts a guest thread; uninstall() puts the defaults back (tests).
void install(const Options& options);
void uninstall();

// M15-D5: exercise the actual native CPU thread-local state on two host threads before guest code starts.
// Uses no kernel objects or guest allocations, so it cannot change a deterministic guest layout.
bool check_thread_local_storage();

// The host function translated code reaches at `address`: a kernel import's thunk value or an XDK function's start.
// Replaces any earlier entry.
void set_external(uint32_t address, xkrnl::NativeEntry entry);
void clear_externals();

// The calling thread's registers, created on its first use (see above). Stops the process on a thread that has no
// guest stack: one the kernel did not create or adopt.
game::recomp::Cpu& thread_cpu();
// Spec M25-D3: makes the calling host thread, which the kernel neither created nor adopted, one that runs guest code:
// thread_cpu() (and thread_cpu_fast()) become a Cpu with ESP `esp` and the fs: bases given, and the thread's
// floating-point environment is prepared (M15-D13). The thread must never enter the kernel: it has no Xbox identity.
game::recomp::Cpu& adopt_thread_cpu(uint32_t esp, uint32_t fs_base, uint32_t tib_base);
// thread_cpu() without the C++ thread_local on the PS Vita, where every thread_local access goes through emulated TLS
// (__emutls_get_address and pthreads: about 3 us, measured as 1 ms a frame on the title's game thread, 2026-10-21): a
// small table keyed by the thread's TPIDRURO register, which the system keeps per thread. Elsewhere thread_cpu().
game::recomp::Cpu& thread_cpu_fast();

// xkrnl's guest-call hook: runs the translation at `fn` with `count` dword arguments on the calling thread's guest
// stack and returns its EAX. ESP is back where it was afterwards, for a stdcall callee and a cdecl one alike.
uint32_t call_guest(xmem::GuestAddr fn, const uint32_t* args, uint32_t count);

// The translation's call_external hook: runs the adapter registered for `target` on `c`. When nothing is registered
// there it stops the run (the native host's trap, like the hybrid host's trap stubs), with a line naming the address,
// or the kernel function its import id stands for, and the caller's return address, [ESP].
void call_external(game::recomp::Cpu& c, uint32_t target);

// What the runtime does when translated code reaches something it cannot run: an address with no translation and no
// host function, a kernel function with no implementation, guest code on a thread with no guest stack. It is given one
// line starting "TRAP " (the hybrid host's word for the same stop). The host's ends the process; the default prints
// the line and aborts. A handler that returns (a test's) makes the call return with the registers as they were.
using StopHandler = void (*)(const char* line);
void set_stop_handler(StopHandler handler);   // nullptr restores the default

}  // namespace native
