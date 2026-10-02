#pragma once
#include <xplat/xplat.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

#include "low_pool.h"
#include "xkrnl/kernel.h"
#include "xkrnl/kpcr.h"
#include "xkrnl/xbox_types.h"

namespace xkrnl::detail {

struct KernelState;

// Host threads also run host code (logging, the crash filter, the trap handler), so every guest thread gets at
// least this much stack, whatever the guest asked for (spec M2 §4.3; M1 used the same minimum).
constexpr uint32_t kMinStack = 0x40000;

// Upper bound on one thread's TLS area. A real XBE's is a few dozen bytes; the host rejects XBEs whose TLS block
// exceeds the same 1 MiB (host/xbe/xbe.cpp kMaxTlsBytes), and guest-chosen sizes (XAPI's TlsDataSize) must not be
// able to wrap the 32-bit size arithmetic in ThreadManager::create.
constexpr uint32_t kMaxTlsSize = 0x100000;

// An I/O completion routine queued for a thread. It runs during that thread's next alertable wait (spec M2 §4.2).
struct UserApc {
    PIO_APC_ROUTINE routine = nullptr;
    PVOID context = nullptr;
    IO_STATUS_BLOCK* iosb = nullptr;
};

// One Xbox thread as the kernel sees it (spec M2 §4.3). The context lives in the low pool, so every address the
// guest can read out of its fake KPCR is below 2 GB.
//
// TLS layout (the Xbox one, verified in Ghidra):
//   tls_data -> [dword: tls_data + 4][template copy, then zero fill ...]          tls_size bytes in all
//   KPCR.StackBase = tls_data + tls_size. The XBE entry (0x00148023) sets _tls_index = -tls_size / 4, so
//   the CRT's [StackBase + _tls_index * 4] reads the first dword.
// The kernel only allocates the zeroed area. XAPI's thread startup (0x00147EBB) fills in the first dword and the
// template for every thread XAPI creates. The entry thread has no XAPI startup, so init_tls_like_xapi() does the
// same for it.
struct ThreadContext {
    // First, so it is 16-byte aligned like the pool block this struct is constructed in. (alignas would say so
    // outright, but then MSVC warns about the padding at the end of the struct.)
    uint8_t kpcr[kKpcrSize] = {};
    KernelState* owner = nullptr;         // the kernel that created this context
    uint8_t* kthread = nullptr;           // kKthreadSize zeroed bytes (the KTHREAD/ETHREAD)
    uint8_t* tls_area = nullptr;          // the pool block that holds the TLS area
    uint8_t* tls_data = nullptr;          // KTHREAD.TlsData, inside tls_area
    uint32_t tls_size = 0;
    uint32_t unique_id = 0;               // ETHREAD.UniqueThread, which is also the Xbox thread id
    EntryPoint host_entry = nullptr;      // the XBE entry point (entry thread only)
    // Signaled when something this thread may be waiting for changes. Guarded by the dispatcher lock, like `apcs`.
    xplat_cond* wake = nullptr;
    std::vector<UserApc> apcs;
    bool adopted = false;                 // a host thread the kernel did not create (see current_thread)
};
// The "16-byte aligned" claim on ThreadContext::kpcr relies on it being the first member.
static_assert(offsetof(ThreadContext, kpcr) == 0, "kpcr must be the first member of ThreadContext");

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
    // Creates a context for a host thread the kernel did not start and remembers it, to free it with the kernel.
    ThreadContext* adopt();

private:
    KernelState& owner_;
    LowPool& pool_;
    std::mutex adopted_lock_;
    std::vector<ThreadContext*> adopted_;
    // Xbox thread ids look like handles: multiples of 4, never 0.
    std::atomic<uint32_t> next_id_{4};
};

}  // namespace xkrnl::detail
