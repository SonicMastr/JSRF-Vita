#pragma once
// The Xbox kernel (xboxkrnl.exe) reimplemented as a C++ object (spec M2 §4). This is the host-facing API; the
// functions the guest calls will be declared in xkrnl/functions.h (added with the first kernel functions).
#include <xmem/guest.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "xkrnl/adapter.h"
#include "xkrnl/callconv.h"
#include "xkrnl/exports.h"

namespace xkrnl {

namespace detail {
struct KernelState;
// Destroys a KernelState wherever create_state put it (libs/xkrnl/src/state_storage.h).
struct StateDeleter {
    void operator()(KernelState* state) const;
};
}

enum class LogLevel : uint8_t { Info, Warn, Error };

// What only the host can do, handed to the kernel when it is created.
struct HostHooks {
    // Makes `kpcr` the calling thread's fake KPCR, so rewritten fs: instructions read it (the host keeps it in a
    // TLS slot, spec §6.2 step 5); nullptr clears it. May itself be null where no patched guest code runs (tests).
    void (*install_kpcr)(void* kpcr) = nullptr;
    // Receives every kernel log line, without a trailing newline. Null drops them.
    void (*log)(LogLevel level, const char* message) = nullptr;
    // Deterministic mode: no guest thread can run and nothing is scheduled (spec M4b-D5, amendment A11). `message` is
    // the logged `lockstep: deadlock ...` line. jsrf.exe ends the process with exit code 4. Null (tests): the run
    // token goes idle, and the next thread that becomes ready takes it.
    void (*lockstep_failed)(const char* message) = nullptr;
};

// A read-only view of bytes owned by someone else. This library is C++17, which has no std::span, so this is the
// small part of it that is needed. It converts from an array and from anything with data() and size(), which
// includes std::span<const uint8_t> in C++20 code (the host).
class ByteView {
public:
    ByteView() = default;
    ByteView(const uint8_t* data, size_t size) : data_(data), size_(size) {}
    template <size_t N>
    ByteView(const uint8_t (&array)[N]) : data_(array), size_(N) {}
    template <typename Container,
              typename = std::enable_if_t<std::is_convertible_v<decltype(std::declval<const Container&>().data()),
                                                                const uint8_t*>>>
    ByteView(const Container& c) : data_(c.data()), size_(c.size()) {}

    const uint8_t* data() const { return data_; }
    size_t size() const { return size_; }

private:
    const uint8_t* data_ = nullptr;
    size_t size_ = 0;
};

// The XBE's TLS template (spec §4: TLS directory at 0x001E0C2C), which the entry thread's TLS is built from.
struct TlsTemplate {
    ByteView raw;                   // initialized TLS data; must outlive the kernel
    uint32_t zero_fill = 0;         // bytes of zeros that follow it
};

// A range of address space the host gives the kernel for the guest arena (spec M4b-D2, M14-D1): a reservation, or
// memory already committed (`committed`, jsrf.exe's .arena image section).
struct GuestArenaRange {
    void* base = nullptr;   // null: the kernel reserves its own
    size_t size = 0;
    // The range is committed memory already (jsrf.exe's .arena image section, spec M14-D1), not a reservation: the
    // arena then commits and decommits pages itself, by zeroing them and changing their protection.
    bool committed = false;
};

// The size of the slot the host reserves for the KernelState object (spec M4b-D12); state_storage.cpp checks at compile
// time that the object fits.
constexpr size_t kKernelStateSlotBytes = 0x100000;

// Guest address and bytes.
struct MemoryRun {
    uint32_t base = 0;
    uint32_t size = 0;
};

// M15-D4: whole arena peaks, including the fixed low pool and guest stack blocks. peak_end is exclusive.
struct ArenaUsage {
    size_t peak_reserved_bytes = 0;
    size_t peak_committed_bytes = 0;
    uint32_t peak_end = 0;
};

// M15-D5: committed backing is an upper bound on host stack use, including Windows guard pages.
struct HostStackUsage {
    uint32_t id = 0;
    size_t reserved_bytes = 0;
    size_t committed_bytes = 0;
    bool exited = false;
};

// The host stack of one guest thread, as the guest addresses [low, high) it occupies, and the thread's id (the
// ETHREAD.UniqueThread that PsCreateSystemThreadEx returns). Spec M4b-D12. Hybrid host only: there guest and host
// addresses are the same, and a guest thread's host stack is where the guest code's frames are; a native host's
// guest stacks are its stack blocks (spec M14-D8).
struct StackRange {
    uint32_t id = 0;
    uint32_t low = 0;
    uint32_t high = 0;
};

struct Config {
    std::string data_dir;       // host folder behind \Device\CdRom0 (the Xbox D: drive), UTF-8
    std::string userdata_dir;   // host folder holding the hard-disk partitions, UTF-8
    TlsTemplate tls;
    // The guest arena's address range (spec M4b-D2, M14-D1): in jsrf.exe the 128 MB at 0x02000000 of its .arena image
    // section, committed already; in the unit tests the guest block's reservation (tests/support/guest_block.h). Left
    // null, the kernel reserves its own 96 MB anywhere below 2 GB.
    GuestArenaRange arena;
    // Deterministic mode (spec M4b-D12): the address range jsrf.exe keeps at 0x0A000000 for the KernelState object, so
    // that the object's address, which host code leaves behind as stack residue, is the same on every run.
    // kKernelStateSlotBytes long: a reservation the kernel commits as it needs and decommits again, or committed memory
    // it uses in place (`committed`, jsrf.exe's .arena image section, spec M14-D1). Used only
    // when `deterministic` is set; with no slot given (unit tests) or in normal mode the object is on the host heap.
    // The host refuses to start a deterministic run without the slot (host/guest_arena.h).
    GuestArenaRange state_slot;
    // Deterministic mode (spec M4b-D3): the virtual clock (M4b-D4) and the run token (M4b-D5). Off: the host-timed
    // kernel of M2-M4a, unchanged.
    bool deterministic = false;
    // Deterministic mode only. true: before each clock move the moving thread sleeps until host time has caught up, so
    // a run is watchable (spec M4b §4.2 "Pacing"); false (--unpaced): virtual time runs as fast as the host computes.
    bool paced = true;
    // Deterministic mode (spec M4b-D13): the XBE's address range [begin, end). A function pointer in it is guest code,
    // which the host runs on the guest stack; anything else (a host function, a patched stub) runs where it is called.
    uint32_t guest_code_begin = 0;
    uint32_t guest_code_end = 0;
    // A native host (spec M14-D8): every guest thread gets the hybrid host's stack block in every mode, not only in
    // deterministic mode, because translated code keeps its x86 stack in guest memory. guest_stack_start() is its
    // first ESP.
    bool guest_stack_blocks = false;
    // The least host stack a guest thread's host thread gets, whatever guest stack it asks for (0: the guest stack's
    // size, at least 256 KB). A native host sets 1 MB (spec M14-D8): its guest thread's one host stack holds the
    // translation's frames and all host code, where the hybrid host's host code has its own 512 KB stack. The guest
    // stack (the arena block) keeps the size the guest asked for, so the layout does not change.
    uint32_t host_thread_stack_bytes = 0;
};

// Why the guest stopped (spec M2 §3.1).
enum class ExitReason : uint8_t { AllThreadsExited, ReturnToFirmware, Shutdown };
const char* describe(ExitReason reason);

// The XBE entry point's address: a plain function that takes nothing and ends in RET (0x00148023, spec §4). A unit
// test passes a host routine's id (host_routine).
using EntryPoint = xmem::GuestAddr;

// One kernel function xkrnl implements: the hybrid host points the XBE's thunk slot for `ordinal` at `function`
// (spec M2 §3.3); a native host calls `native`, the function's adapter, from translated code (spec M14-D7). `conv`
// comes from the function's own type (see implementation_entry.h).
struct Implementation {
    uint16_t ordinal;
    const void* function;
    CallConv conv;
    NativeEntry native = nullptr;
};

// Every implemented kernel function. The order is not significant: rows are grouped by function family, in
// ordinal order within a group.
const std::vector<Implementation>& implementations();

// The run token's progress, for the host's watchdog (spec M4b-D10, amendment A2).
struct LockstepProgress {
    uint64_t progress = 0;   // grows at every hand-off at a blocking point or exit and every clock move to a deadline
                             // (not at yields, preemptions or the 1 us read steps)
    uint64_t handoffs = 0;   // grows at every hand-off of the run token to another thread, yields and preemptions included
    bool has_holder = false;
    bool pacing = false;
    uint32_t holder_id = 0;
    uint64_t holder_host_thread = 0;   // xplat_thread_current_id() of the holder
};

class Kernel {
public:
    Kernel(Config config, HostHooks hooks);
    // Waits until every guest thread has finished its last access to the kernel, then destroys it: guest threads
    // use the kernel's state (pool, thread contexts) until they end. A guest thread that never ends blocks the
    // destructor, including a thread created suspended and never resumed (callers must resume or finish their
    // threads). Call wait_for_exit() first when the guest should be given time to stop on its own.
    ~Kernel();
    Kernel(const Kernel&) = delete;
    Kernel& operator=(const Kernel&) = delete;

    // Makes this the kernel the guest-callable functions use. One kernel is current at a time; destroying the
    // current kernel leaves none current.
    void make_current();

    // Runs `entry` on a new Xbox thread. Its TLS is set up the way XAPI's thread startup (0x00147EBB) sets up the
    // threads XAPI creates (spec M2 §4.3), and its host stack is at least detail::kMinStack bytes.
    bool start_entry_thread(EntryPoint entry, uint32_t stack_size, std::string& err);

    // Starts the kernel's service threads: the 1 ms KeTickCount updater and the timer/DPC thread (spec M2 §4.2,
    // §4.6). The host calls it once before starting the entry thread. Calling it again does nothing. They stop when
    // the kernel is destroyed.
    void start_services();

    // Blocks until every guest thread has exited or the guest asked to stop (spec M2 §3.1).
    ExitReason wait_for_exit();

    // wait_for_exit() with a time limit, for a caller that has other work: the host's render loop polls it with 0
    // between frames (spec M3a §4.5). nullopt if the guest has not asked to stop within timeout_ns.
    std::optional<ExitReason> wait_for_exit_for(uint64_t timeout_ns);

    // Storage for kernel data export `ordinal` (KeTickCount, ExEventObjectType, ...), in the low pool and valid for
    // the kernel's life; nullptr if `ordinal` is not a data export JSRF imports (spec M2 §4.4).
    void* data_export(uint32_t ordinal);

    // The committed pages of every NtAllocateVirtualMemory reservation, in address order (spec M4b-D8 "heap").
    std::vector<MemoryRun> committed_virtual_memory() const;
    ArenaUsage arena_usage() const;
    std::vector<HostStackUsage> host_stack_usage() const;

    // The host stack range of every guest thread this kernel started, including threads that have exited, in address
    // order (spec M4b-D12). Empty where the platform cannot tell a thread's stack range (xplat_thread_stack_range).
    std::vector<StackRange> guest_stack_ranges() const;

    // Deterministic mode: the virtual clock in nanoseconds since the kernel started (read without moving it); nullopt
    // in normal mode. The render loop counts --run-for with it (plan ruling R10).
    std::optional<uint64_t> virtual_time_ns() const;

    // Deterministic mode: the run token's progress for the host's watchdog (spec M4b-D10); nullopt in normal mode.
    std::optional<LockstepProgress> lockstep_progress() const;

private:
    std::unique_ptr<detail::KernelState, detail::StateDeleter> state_;
};

// For the QPC replacement (xapi, spec M4b-D4): in deterministic mode, a guest-visible read of the current kernel's
// virtual clock in nanoseconds (only the token holder's reads move the clock 1 us on, amendment A5); nullopt
// in normal mode or with no current kernel.
std::optional<uint64_t> read_virtual_clock_ns();
// The current kernel's virtual clock without moving it (host code that must not step it); nullopt like above.
std::optional<uint64_t> virtual_clock_now_ns();
// In deterministic mode, how many times the current kernel's run token has passed to another thread
// (LockstepProgress::handoffs); nullopt in normal mode or with no current kernel. The A/B harness reads it to know
// whether other guest code ran during a call (spec M7-D4).
std::optional<uint64_t> token_handoffs();
// Spec M18-D0's scene signature: the Xbox path, as the game gave it, of the last file a successful NtCreateFile or
// NtOpenFile opened in this process (a directory does not count, nor does a refused open); "" before any. Host state,
// read from any thread.
std::string last_opened_file();

// NtAllocateVirtualMemory and NtFreeVirtualMemory for host callers (game::kernel's services, spec M11-D2): the guest's
// base address and size, in host variables, in and out (spec M14-D2: the exports read and write them in guest memory).
int32_t allocate_virtual_memory(xmem::GuestAddr& base, uint32_t zero_bits, uint32_t& size, uint32_t allocation_type,
                                uint32_t protect);
int32_t free_virtual_memory(xmem::GuestAddr& base, uint32_t& size, uint32_t free_type);
// The guest arena's block generation: it moves whenever a block is reserved or released (any Nt*, Mm* or pool
// allocation that makes or frees a block), and only then, so MmQueryAllocationSize gives every address the same answer
// while it stays the same. Host callers that ask that question often (xd3d8's draws, spec M18-D4.1) remember the answer
// with the generation. Any thread; 0 with no current kernel.
uint64_t arena_block_generation();

// KeDelayExecutionThread for host code on a guest thread (the host's CRI glue, xd3d8's vblank wait): `interval` in
// 100 ns, negative for relative, as the LARGE_INTEGER the export reads from guest memory. Returns its NTSTATUS.
int32_t delay_execution(int8_t wait_mode, bool alertable, int64_t interval);
// SHA-1 of host bytes, the computation behind XcSHAInit/Update/Final (the host's hash log header).
void sha1(const void* data, size_t length, uint8_t digest[20]);

// Routines the kernel calls (spec M14-D5, D6): thread start and system routines, DPCs, APCs, I/O completions, and the
// libraries' guest callbacks. Each takes dword arguments, stdcall or cdecl (the caller restores the stack).
//
// A host routine goes where the guest would put a routine's address (a DPC of a library's own timer, a unit test's
// thread routine): it receives the routine's dword arguments and returns its EAX.
using HostRoutine = uint32_t (*)(const uint32_t* args, uint32_t count);
// The routine's id, 0xFFFF0000 + n, where no Xbox code lies. The same function always gets the same id.
xmem::GuestAddr host_routine(HostRoutine routine);
bool is_host_routine(xmem::GuestAddr address);
// A host object that a host routine needs back, passed where the guest would put a context value (a DPC's
// DeferredContext, 32 bits on every host): its id, 1 or more. Release it before the object goes away.
uint32_t host_context(void* object);
void* host_context_object(uint32_t id);   // nullptr for an unknown or released id
void release_host_context(uint32_t id);
// How guest code is called. 32-bit Windows builds call the XBE's code at its own address (call_guest below, on the
// guest stack when the thread has a stack block); a native host installs a caller that runs the code's translation
// (spec M14-D6). Other builds stop the process when guest code is called before a caller is installed. On the hybrid
// host a guest code address is used as a host address without xmem: the XBE's code really is there (spec §6.1),
// whereas guest data addresses always go through xmem.
using GuestCaller = uint32_t (*)(xmem::GuestAddr fn, const uint32_t* args, uint32_t count);
void set_guest_caller(GuestCaller caller);   // nullptr restores the build's default
// The return address a host->guest call leaves on the guest stack, on every host (spec M14-D10): the native host
// pushes it and never executes it (translated code returns by C++ return); the hybrid host's CALL pushes its own
// address and writes this over it when the call returns, so the stack bytes the game may read later are the same. No
// code address is: the XBE's code is below 0x00300000 and the Xbox kernel's addresses start at 0x80000000.
constexpr uint32_t kGuestCallReturnAddress = 0xFFFEFFF0;
// Calls the routine at `fn` (a host routine's id, or guest code) with `count` dword arguments; returns its EAX.
uint32_t call_routine(xmem::GuestAddr fn, const uint32_t* args, uint32_t count);

// Guest and host stacks (spec M4b-D13). In deterministic mode every guest thread runs guest code on a guest stack and
// host code on a separate host stack, both in the guest arena.
// True when this build can switch stacks (32-bit Windows).
bool stack_switch_supported();
// A native host (spec M14-D8): the first ESP of the calling thread's guest stack, at the top of its stack block. A
// host thread the kernel adopted (the timer/DPC thread, which runs guest DPCs in normal mode) gets its block on the
// first call. 0 when the kernel gives no stack blocks (Config::guest_stack_blocks off, no run token) or the calling
// thread is not the kernel's.
uint32_t guest_stack_start();
// Spec M19-D2: jsrf-native's serial draw thread runs the game thread's draw job on a host worker while the game
// thread waits in host code (never inside the kernel). For the job the worker becomes that Xbox thread: the same
// thread context, so the same fake KPCR, KTHREAD, TLS area and run-token slot, and nothing is allocated (the worker
// impersonates before its first kernel call, so the kernel never adopts it). One host thread at a time may run guest
// code or call the kernel as a given Xbox thread; the caller guarantees it.
using ThreadIdentity = const void*;
ThreadIdentity current_thread_identity();   // the calling thread's Xbox thread, or nullptr (it adopts nothing)
void impersonate(ThreadIdentity identity);  // the calling host thread becomes that Xbox thread
void end_impersonation();                   // and stops being it: it is no Xbox thread afterwards
// The guest address of the calling thread's fake KPCR, which translated code reads fs: from (Cpu::fs_base, and
// Cpu::tib_base: its first 0x1C bytes are the NT_TIB); 0 when the calling thread is not the kernel's.
xmem::GuestAddr current_kpcr();
// The stub the host puts between a patched guest call and its host target: `push target; jmp <the switch>`.
constexpr size_t kGuestEntryStubBytes = 10;
// Writes that stub at `code` (kGuestEntryStubBytes, executable). False when the build cannot switch stacks.
bool write_guest_entry_stub(uint8_t* code, const void* target);
// For host code that calls a guest function pointer (xd3d8's vblank callback): true when the calling thread runs on
// a stack block, and then call_guest() must be used, which runs `fn` (stdcall or cdecl, `count` dword arguments) on
// the guest stack and returns its EAX.
bool on_guest_thread_stacks();
uint32_t call_guest(const void* fn, const uint32_t* args, uint32_t count);

// call_guest with the registers the other conventions use (spec M7-D4): ECX and EDX are loaded before the call
// (thiscall's this, fastcall's first two arguments), and EAX and EDX come back, with ST0 popped into `st0` when
// `float_return` (a float or double result). `args` are the stack dwords only.
struct GuestRegs {
    uint32_t eax = 0;
    uint32_t ecx = 0;              // in
    uint32_t edx = 0;              // in and out
    uint32_t float_return = 0;     // in: 1 pops ST0 into st0
    double st0 = 0;                // out
};
GuestRegs call_guest_regs(const void* fn, const uint32_t* args, uint32_t count, GuestRegs in);

// For host code that crosses between the guest and host stacks itself instead of through the stubs above (the
// recompiled rows' entries and calls on the hybrid host, spec M13-D11, which keep every register exact). A thread on a
// stack block has this state; host code that switches to the host stack must put its frame below `host_sp` and move
// `host_sp` below it while it runs, so nested entries stack up beneath. Assembly reads it at these offsets.
struct StackSwitchState {
    uint32_t host_sp = 0;     // +0: where the next guest->host entry puts its frame (below the host frames in use)
    uint32_t guest_sp = 0;    // +4: where the next host->guest call starts (below the guest frames in use)
    uint32_t host_low = 0;    // +8: the host stack, [host_low, host_high)
    uint32_t host_high = 0;   // +12
};
// The offset from fs: of the TLS slot that holds the calling thread's StackSwitchState* (null on a thread that is not
// on a stack block): `mov eax, fs:[offset]`. 0 when the build cannot switch stacks.
uint32_t stack_switch_tls_offset();

// For host code reached through a guest-entry stub (the stack scrub, spec M11-D8): the guest stack below that entry,
// [*low, *top). `top` is the entry's register save area, which the stub reads on its way back (the guest's return
// address is 28 bytes above it); `low` is the bottom of the thread's guest stack. False when the calling thread does
// not run on a stack block.
bool guest_stack_below_entry(uint32_t* low, uint32_t* top);

}  // namespace xkrnl
