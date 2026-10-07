#include "thread_context.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

#include "kernel_state.h"
#include "ke_dispatcher.h"

namespace xkrnl::detail {
namespace {

// The calling thread's Xbox thread. The generation tells a context of the current kernel from one left behind by
// a kernel that has since been destroyed (tests create one kernel per case); a stale pointer is never read.
thread_local ThreadContext* t_current = nullptr;
thread_local uint64_t t_current_generation = 0;
// The install hook of the kernel that bound this thread, kept so unbind can clear the KPCR even when that kernel
// is no longer the current one.
thread_local void (*t_install_kpcr)(void*) = nullptr;

// The guest address of a pool pointer, as the game reads it from the KPCR and KTHREAD (spec M14-D2): every pointer
// stored here comes from the low pool, which is guest memory.
uint32_t addr32(const void* p) {
    return xmem::guest(p);
}

void put32(uint8_t* base, uint32_t offset, uint32_t value) {
    std::memcpy(base + offset, &value, 4);
}

}  // namespace

uint32_t xapi_tls_size(const TlsTemplate& tls) {
    const uint64_t data = uint64_t(tls.raw.size()) + tls.zero_fill;
    const uint64_t size = (data + 15) / 16 * 16 + 4;
    return size > UINT32_MAX ? UINT32_MAX : uint32_t(size);
}

void init_kpcr(ThreadContext& t) {
    std::memset(t.kpcr, 0, kKpcrSize);
    put32(t.kpcr, kpcr_off::StackBase, addr32(t.tls_data + t.tls_size));   // TLS indexing base, see ThreadContext
    put32(t.kpcr, kpcr_off::StackLimit, addr32(t.tls_data));               // unread; kept below StackBase
    put32(t.kpcr, kpcr_off::Self, addr32(t.kpcr));
    put32(t.kpcr, kpcr_off::SelfPcr, addr32(t.kpcr));
    put32(t.kpcr, kpcr_off::Prcb, addr32(t.kpcr + kpcr_off::PrcbData));
    t.kpcr[kpcr_off::Irql] = 0;   // PASSIVE_LEVEL
    put32(t.kpcr, kpcr_off::CurrentThread, addr32(t.kthread));
    put32(t.kthread, kthread_off::TlsData, addr32(t.tls_data));
    put32(t.kthread, kthread_off::UniqueThread, t.unique_id);
}

void init_tls_like_xapi(ThreadContext& t, const TlsTemplate& tls) {
    if (t.tls_size < 4) return;   // no room even for the pointer slot
    uint8_t* block = t.tls_data + 4;
    put32(t.tls_data, 0, addr32(block));
    const size_t n = std::min<size_t>(tls.raw.size(), t.tls_size - 4);
    if (n) std::memcpy(block, tls.raw.data(), n);
    // The zero fill needs nothing: the area came zeroed from the pool.
}

void bind_current_thread(ThreadContext& t) {
    t_current = &t;
    t_current_generation = t.owner->generation;
    t_install_kpcr = t.owner->hooks.install_kpcr;
    if (t_install_kpcr) t_install_kpcr(t.kpcr);
}

void unbind_current_thread() {
    if (t_install_kpcr) t_install_kpcr(nullptr);
    t_install_kpcr = nullptr;
    t_current = nullptr;
    t_current_generation = 0;
}

ThreadContext* current_thread_or_null() {
    const KernelState* k = state_or_null();
    return (k && t_current && t_current_generation == k->generation) ? t_current : nullptr;
}

ThreadContext& current_thread() {
    if (ThreadContext* t = current_thread_or_null()) return *t;
    KernelState& k = state();
    ThreadContext* t = k.threads.adopt();
    if (!t) {
        std::fprintf(stderr, "xkrnl: cannot create a thread context (pool full, TLS too large, or no condition variable)\n");
        std::abort();
    }
    // Not bind_current_thread(): that would install the fake KPCR over the host thread's own fs: slot.
    t_current = t;
    t_current_generation = k.generation;
    return *t;
}

ThreadManager::~ThreadManager() {
    // Adopted contexts belong to host threads that never exit through the kernel, so they are freed here.
    for (ThreadContext* t : adopted_) destroy(t);
}

ThreadContext* ThreadManager::adopt(uint32_t tls_size) {
    ThreadContext* t = create(tls_size, /*guest_thread=*/false);
    if (!t) return nullptr;
    t->adopted = true;
    t->started = true;   // a host thread that is already running has no start gate
    std::lock_guard<std::mutex> guard(adopted_lock_);
    adopted_.push_back(t);
    return t;
}

ThreadContext* ThreadManager::create(uint32_t tls_size, bool guest_thread) {
    if (tls_size > kMaxTlsSize) return nullptr;   // also keeps tls_size + 16 below from wrapping
    // nothrow: callers (an export's adopt path among them) expect nullptr when memory runs out, not an exception.
    auto* t = new (std::nothrow) ThreadContext();
    if (!t) return nullptr;
    t->owner = &owner_;
    t->kpcr = static_cast<uint8_t*>(pool_.alloc(kKpcrSize));
    // The KTHREAD is the body of the thread object (spec M2 §4.1). The context owns the object's first pointer
    // reference until the thread ends; handles add their own.
    t->kthread = static_cast<uint8_t*>(owner_.ob.create(owner_.ob.thread_type, kKthreadSize));
    // 16 spare bytes let tls_data sit 4 bytes below a 16-byte boundary, so the block XAPI copies the template into
    // (tls_data + 4) is 16-byte aligned. Pool blocks are 16-aligned, so tls_area + 12 does that.
    t->tls_area = static_cast<uint8_t*>(pool_.alloc(size_t(tls_size) + 16));
    if (!t->kpcr || !t->kthread || !t->tls_area) {
        destroy(t);
        return nullptr;
    }
    t->tls_data = t->tls_area + 12;
    t->tls_size = tls_size;
    t->unique_id = guest_thread ? next_id_.fetch_add(4) : 0;
    t->wake = xplat_cond_create();
    if (!t->wake) {
        destroy(t);
        return nullptr;
    }
    init_kpcr(*t);
    // The thread object is waitable: signaled once the thread has ended. (Size is the XDK's object size in dwords;
    // nothing reads it.)
    init_dispatcher_header(*reinterpret_cast<DISPATCHER_HEADER*>(t->kthread), ThreadObject, 0, 0);
    std::lock_guard<std::mutex> guard(by_object_lock_);
    by_object_[t->kthread] = t;
    return t;
}

ThreadContext* ThreadManager::find(const void* kthread) const {
    std::lock_guard<std::mutex> guard(by_object_lock_);
    const auto it = by_object_.find(kthread);
    return it == by_object_.end() ? nullptr : it->second;
}

void ThreadManager::forget(const ThreadContext* t) {
    std::lock_guard<std::mutex> guard(by_object_lock_);
    by_object_.erase(t->kthread);
}

void ThreadManager::destroy(ThreadContext* t) {
    if (!t) return;
    if (t->kthread) {
        forget(t);   // normally already done by finish_guest_thread; harmless twice
        owner_.ob.dereference(t->kthread);   // open handles keep the object alive after this
    }
    pool_.free(t->tls_area);
    pool_.free(t->kpcr);
    if (t->wake) xplat_cond_destroy(t->wake);
    delete t;
}

}  // namespace xkrnl::detail
