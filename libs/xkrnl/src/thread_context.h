#pragma once
#include <xplat/xplat.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <map>
#include <mutex>
#include <vector>

#include "low_pool.h"
#include "run_token.h"
#include "stack_switch.h"
#include "xkrnl/kernel.h"
#include "xkrnl/kpcr.h"
#include "xkrnl/xbox_types.h"

namespace xkrnl::detail {

struct KernelState;

// Host threads also run host code (logging, the crash filter, the trap handler), so every guest thread gets at
// least this much stack, whatever the guest asked for (spec M2 §4.3; M1 used the same minimum).
constexpr uint32_t kMinStack = 0x40000;

// Upper bound on one thread's TLS area. A real XBE's is a few dozen bytes; the host rejects XBEs whose TLS block
// exceeds the same 1 MiB (host_common/xbe/xbe.cpp kMaxTlsBytes), and guest-chosen sizes (XAPI's TlsDataSize) must not be
// able to wrap the 32-bit size arithmetic in ThreadManager::create.
constexpr uint32_t kMaxTlsSize = 0x100000;

// An I/O completion routine queued for a thread. It runs during that thread's next alertable wait (spec M2 §4.2).
struct UserApc {
    PIO_APC_ROUTINE routine = 0;
    PVOID context = 0;
    xmem::GuestPtr<IO_STATUS_BLOCK> iosb;
};

// One Xbox thread as the kernel sees it (spec M2 §4.3). The context itself is host state on the host heap; what
// the guest can read (the fake KPCR, the KTHREAD and the TLS area) is in the low pool, in blocks of Xbox sizes that
// are the same on every host (spec M14-D4), so every address the guest reads out of its fake KPCR is a guest one.
//
// TLS layout (the Xbox one, verified in Ghidra):
//   tls_data -> [dword: tls_data + 4][template copy, then zero fill ...]          tls_size bytes in all
//   KPCR.StackBase = tls_data + tls_size. The XBE entry (0x00148023) sets _tls_index = -tls_size / 4, so
//   the CRT's [StackBase + _tls_index * 4] reads the first dword.
// The kernel only allocates the zeroed area. XAPI's thread startup (0x00147EBB) fills in the first dword and the
// template for every thread XAPI creates. The entry thread has no XAPI startup, so init_tls_like_xapi() does the
// same for it.
struct ThreadContext {
    uint8_t* kpcr = nullptr;              // the fake KPCR: a kKpcrSize pool block (16-byte aligned, like all of them)
    KernelState* owner = nullptr;         // the kernel that created this context
    uint8_t* kthread = nullptr;           // the body of the thread object: KTHREAD/ETHREAD, kKthreadSize bytes
    uint8_t* tls_area = nullptr;          // the pool block that holds the TLS area
    uint8_t* tls_data = nullptr;          // KTHREAD.TlsData, inside tls_area
    uint32_t tls_size = 0;
    uint32_t unique_id = 0;               // ETHREAD.UniqueThread, which is also the Xbox thread id
    EntryPoint entry = 0;                 // the XBE entry point (entry thread only)
    // Signaled when something this thread may be waiting for changes. Guarded by the dispatcher lock, like `apcs`.
    xplat_cond* wake = nullptr;
    std::vector<UserApc> apcs;
    bool adopted = false;                 // a host thread the kernel did not create (see current_thread)
    // Set by PsCreateSystemThreadEx (null for the entry thread and adopted threads).
    PKSTART_ROUTINE start_routine = 0;
    PVOID start_context = 0;
    PKSYSTEM_ROUTINE system_routine = 0;
    // CreateSuspended: the thread waits at its start gate while this is above 0 (spec M2 §4.3). This and `started`
    // are guarded by the dispatcher lock. `started` means the thread is past its start gate and running; the entry
    // thread and adopted host threads have no gate, so they are marked started when they are set up.
    ULONG suspend_count = 0;
    bool started = false;
    // Spec M18-D1, D5: the host time (xplat_monotonic_ns) of the NtResumeThread that ended this started thread's own
    // suspension; 0 when none is pending. Its NtSuspendThread records the wake-to-run latency (self_resume_latency) and
    // clears it. Guarded by the dispatcher lock; host state only.
    uint64_t resume_stamp_ns = 0;
    // KeSetBasePriorityThread's increment, kept here (spec M2 §4.3). `priority_pending`: set before the thread
    // started, so the thread applies it to itself at its start gate.
    LONG base_priority = 0;
    bool priority_pending = false;
    ULONG disable_boost = 0;   // KeSetDisableBoostThread; the host has no equivalent, so it is only remembered
    // Deterministic mode (spec M4b-D5): this thread's place with the run token. Guarded by the dispatcher lock.
    TokenSlot token;
    // Deterministic mode (spec M4b-D13): the thread's guest and host stacks in the arena. Only the thread itself
    // touches it.
    ThreadStacks stacks;
    uint32_t stack_bytes = kMinStack;   // the guest stack the thread asked for (at least kMinStack)
    bool exit_hands_on_token = false;   // begin_thread_exit's result, carried off the stack block (spec M4b-D13)
};
// TLS area size the XBE entry computes for a template (0x00148023): align16(raw size + zero fill) + 4.
// Saturates at UINT32_MAX instead of wrapping, so an oversized template is rejected by ThreadManager::create.
uint32_t xapi_tls_size(const TlsTemplate& tls);
// Fills the fake KPCR and the KTHREAD fields of `t` (spec M2 §4.3 step 1). kthread and tls_data must be set.
void init_kpcr(ThreadContext& t);
// What 0x00147EBB does for the threads XAPI creates: first dword = tls_data + 4, then the template there.
void init_tls_like_xapi(ThreadContext& t, const TlsTemplate& tls);

// Makes `t` the calling thread's Xbox thread and installs its fake KPCR through the host hook.
void bind_current_thread(ThreadContext& t);
// Forgets the calling thread's Xbox thread and clears its fake KPCR.
void unbind_current_thread();
// The calling thread's context, or nullptr if it is not an Xbox thread of the current kernel.
ThreadContext* current_thread_or_null();
// The calling thread's context. A host thread the kernel did not create (a test's main thread, a kernel service
// thread) gets one on first use, so it can wait and own critical sections like any Xbox thread. Its fake KPCR is not
// installed, because no patched guest code runs on it.
ThreadContext& current_thread();

// The end of a guest thread (spec M2 §4.3): lowers a leftover IRQL, signals its thread object, frees the context and
// counts the thread as exited. The host thread must end right after (return from its thread function, or
// xplat_thread_exit).
void finish_guest_thread(ThreadContext& t, NTSTATUS exit_status);
// finish_guest_thread in two halves (spec M4b-D13): begin_thread_exit logs, signals the thread object and chooses the
// next token holder (running due DPCs on this thread), and says whether the token is to be handed on;
// complete_thread_exit frees the thread's memory and hands the token on. A thread on a stack block runs the first half
// on the block and the second after leaving it.
bool begin_thread_exit(ThreadContext& t, NTSTATUS exit_status);
void complete_thread_exit(ThreadContext& t, bool hands_on_token);

// Creates and destroys thread contexts. Thread-safe.
class ThreadManager {
public:
    ThreadManager(KernelState& owner, LowPool& pool) : owner_(owner), pool_(pool) {}
    ~ThreadManager();
    // A context with its fake KPCR filled in (init_kpcr), a zeroed KTHREAD and a zeroed TLS area of tls_size
    // bytes; nullptr if the pool is full, tls_size is above kMaxTlsSize, or no condition variable can be created.
    // guest_thread = false (adopted host threads): the context gets no Xbox thread id (UniqueThread 0), so the ids
    // guest threads get stay the same on every run, whatever the service threads do.
    ThreadContext* create(uint32_t tls_size, bool guest_thread = true);
    void destroy(ThreadContext* t);
    // Creates a context for a host thread the kernel did not start and remembers it, to free it with the kernel. The
    // TLS area is `tls_size` bytes of zeros: the default 0 suits threads that never run guest code. A thread that does
    // (the timer/DPC thread, which calls guest DPC routines) needs the XBE's TLS size and init_tls_like_xapi.
    ThreadContext* adopt(uint32_t tls_size = 0);
    // The context whose thread object body is `kthread`, or nullptr once that thread has ended. Call it with the
    // dispatcher lock held and keep the lock while using the result: finish_guest_thread() calls forget() under that
    // lock, so a context found this way cannot be freed before the lock is released.
    ThreadContext* find(const void* kthread) const;
    // Makes find() stop returning `t`. A context other threads can look up (a running guest thread) must be
    // forgotten with the dispatcher lock held, in the same critical section that signals its thread object
    // (finish_guest_thread), so no caller is still using it afterwards. destroy() calls it without that lock, which
    // is safe for contexts that no other thread can look up:
    //  - A create or start failure in PsCreateSystemThreadEx / start_entry_thread. create() did enter the context in
    //    by_object_, and the failed PsCreateSystemThreadEx did give it a handle, but find() needs the thread object's
    //    address and only a handle (or the object itself) yields that. The handle exists only inside the failing
    //    call: it is written to the caller's out-parameter and closed again before the call returns, and no host
    //    thread was started, so no other thread has seen it.
    //  - Adopted contexts (destroyed with the kernel, when no thread runs).
    void forget(const ThreadContext* t);

private:
    KernelState& owner_;
    LowPool& pool_;
    std::mutex adopted_lock_;
    std::vector<ThreadContext*> adopted_;
    // Context by thread object body. Lock order: the dispatcher lock, then this one.
    mutable std::mutex by_object_lock_;
    std::map<const void*, ThreadContext*> by_object_;
    // Xbox thread ids look like handles: multiples of 4, never 0.
    std::atomic<uint32_t> next_id_{4};
};

}  // namespace xkrnl::detail
