#pragma once
// Separate guest and host stacks in deterministic mode (spec M4b-D13, which resolves risk M4b-R6).
//
// The problem: host code (the kernel, xd3d8, xdsound, xapi) used to run on the guest thread's own stack, below the
// guest's ESP. Whatever it left there (host heap pointers, /GS cookies, handles, values that differ between debug
// and release) stayed behind, and the game reads some of it back through uninitialised locals (survey §10.0: the
// light setter 0x00150A70 copies an uninitialised stack struct with REP MOVSD at 0x00150B6C). The OS also placed the
// stack itself at a different address on every run.
//
// The fix: every guest thread gets one block from the guest arena (ArenaKind::Stack, so a fixed address on every
// run) holding two stacks:
//
//   block: [guard, no access][host stack][guard, no access][guest stack]
//          low addresses                      high addresses (StackBase)
//
// Guest code runs on the guest stack. Every guest->host entry the host patched in (kernel thunks, XDK and game
// replacements) goes through a 10-byte stub, `push target; jmp guest_entry_common`. That routine copies the
// caller's argument dwords onto the host stack, calls the target there (EAX, ECX and EDX as the guest left them; ESI,
// EDI and EBP are not passed, which no supported convention needs), and puts the guest's ESP back the way the callee's
// RET n left the copy. Host->guest calls (thread routines, DPC and APC routines, the vblank callback) go
// through call_guest(), which runs the guest function on the guest stack below the last guest frame. Host residue
// therefore never lands where guest code can read it.
//
// The TEB's StackBase/StackLimit cover the whole block, and the block starts its own SEH chain, ending in a copy of
// the OS's final record, so Windows' exception dispatch and SEHOP accept frames on both stacks.
//
// Only on 32-bit Windows; elsewhere stack_switch_supported() is false and nothing changes. Normal mode never
// switches.
#include <cstddef>
#include <cstdint>

#include <xkrnl/kernel.h>

namespace xkrnl::detail {

struct ThreadContext;

// What guest_entry_common and call_guest read through the TLS slot (public: xkrnl::StackSwitchState, kernel.h). The
// offsets are used by assembly: keep them.
using xkrnl::StackSwitchState;
static_assert(sizeof(StackSwitchState) == 16, "guest_entry_common uses fixed offsets");

// One thread's stack block and what is needed to leave it again.
struct ThreadStacks {
    uintptr_t block = 0;        // the arena block (0: this thread does not switch)
    size_t block_size = 0;
    // The x86 stack switch's state: host addresses, which it loads into ESP (32 bits on that host). Unused elsewhere.
    StackSwitchState sw;
    // The same block in guest addresses, for a native host's translated code (spec M14-D8): the guest stack's first
    // ESP and the terminal SEH record that fs:[0] starts at.
    uint32_t guest_start = 0;
    uint32_t terminal_record = 0;
    uint32_t os_sp = 0;         // an ESP on the thread's own OS stack, below the frames still in use there
    // The TEB fields replaced while the thread runs on the block, restored before it leaves it.
    uint32_t saved_exception_list = 0;
    uint32_t saved_stack_base = 0;
    uint32_t saved_stack_limit = 0;
};

constexpr size_t kStackGuardBytes = 0x10000;   // one allocation granule left reserved: an overflow faults
constexpr size_t kHostStackBytes = 0x80000;    // 512 KB: host code in debug builds (xd3d8 draws) needs room
constexpr size_t kGuestStackTopGap = 0x100;    // guest_entry_common copies a fixed number of dwords above ESP

bool stack_switch_supported();
// xkrnl::stack_switch_tls_offset (kernel.h).
uint32_t stack_switch_tls_offset();

// The routine every guest->host stub jumps to; nullptr when switching is not supported.
const void* guest_entry_common_address();
// Writes the 10-byte stub `push target; jmp guest_entry_common` at `code`. False when switching is not supported.
bool write_guest_entry_stub(uint8_t* code, const void* target);
constexpr size_t kGuestEntryStubBytes = 10;

// Runs `body(t)` on the thread's stack block: allocates the block from the arena (the caller holds the run token,
// so the address is the same on every run), switches ESP and the TEB to it, runs `body` under a top-level exception
// filter, then switches back and restores the TEB. The block is released by release_thread_stacks().
void run_on_thread_stacks(ThreadContext& t, uint32_t guest_stack_bytes, void (*body)(ThreadContext&));
// From anywhere on the block (PsTerminateSystemThread): restores the TEB, moves ESP back to the thread's OS stack and
// calls `exit(t)` there, which must not return.
[[noreturn]] void leave_thread_stacks(ThreadContext& t, void (*exit)(ThreadContext&));
// Gives the block back to the arena. Called by the exiting thread on its OS stack, while it holds the run token.
void release_thread_stacks(ThreadContext& t);

// True when the calling thread runs on a stack block.
bool on_thread_stacks();
// Calls the guest function `fn` with `count` dword arguments (stdcall or cdecl: ESP is restored either way) and
// returns its EAX. When the calling thread is on a stack block and `fn` is guest code, `fn` runs on the guest
// stack; otherwise it is called on the current stack.
uint32_t call_guest(const void* fn, const uint32_t* args, uint32_t count);
// The build's guest caller (xkrnl::set_guest_caller): call_guest at the routine's own address on 32-bit Windows, where
// the XBE's code sits at its guest addresses (spec §6.1); a stop elsewhere.
uint32_t default_guest_caller(xmem::GuestAddr fn, const uint32_t* args, uint32_t count);
// The same with ECX and EDX in and EAX, EDX and ST0 out (xkrnl::call_guest_regs, kernel.h).
GuestRegs call_guest_regs(const void* fn, const uint32_t* args, uint32_t count, GuestRegs in);
// xkrnl::guest_stack_below_entry (kernel.h).
bool guest_stack_below_entry(uint32_t* low, uint32_t* top);

}  // namespace xkrnl::detail
