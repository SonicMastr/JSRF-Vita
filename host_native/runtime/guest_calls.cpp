#include "guest_calls.h"

#include <game/recomp/runtime.h>
#include <game/recomp/ops.h>
#include <xkrnl/kernel.h>
#include <xplat/xplat.h>

#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <unordered_map>

#include "kernel_imports.h"
#include "overrides.h"
#include "x87_profile.h"
#include "floating_point.h"

namespace native {
namespace {

using game::recomp::Cpu;

// The externals table. Written before the game starts and read by every guest thread after, so a lock only guards
// against a test changing it between runs.
std::mutex g_externals_lock;
std::unordered_map<uint32_t, xkrnl::NativeEntry> g_externals;
// The kernel imports' entries, by ordinal (their ids are kKernelImportBase + ordinal, kernel_imports.h): the game calls
// some constantly (RtlEnterCriticalSection, RtlLeaveCriticalSection), so they are found without the lock or a hash.
// Written before the game starts, like the table above.
std::array<xkrnl::NativeEntry, kMaxImportOrdinal + 1> g_imports{};

bool is_import_id(uint32_t address) {
    return address >= kKernelImportBase && address - kKernelImportBase <= kMaxImportOrdinal;
}

game::recomp::Hooks g_hooks;
const game::recomp::X87Ops* g_saved_x87_ops = nullptr;

void forget_thread_cpu(const Cpu* cpu);   // thread_cpu_fast's table (below)

// The calling thread's registers and whether they are set up yet. Its destructor runs as the thread ends: the fast
// lookup must not hand this Cpu to a later thread that happens to get the same thread register.
struct ThreadState {
    Cpu cpu;
    bool ready = false;
    ~ThreadState() { forget_thread_cpu(&cpu); }
};
thread_local ThreadState t_state;

struct TlsProbe {
    xplat_mutex* mutex;
    xplat_cond* changed;
    unsigned ready = 0;
    bool release = false;
    uintptr_t addresses[2]{};
    uint32_t values[2]{};
};
struct TlsProbeStart { TlsProbe* probe; unsigned slot; };

int run_tls_probe(void* argument) {
    const auto& start = *static_cast<TlsProbeStart*>(argument);
    auto& probe = *start.probe;
    xplat_mutex_lock(probe.mutex);
    // Both threads stay alive with different values before either reads its value back (M15-D5).
    t_state.cpu.eax = 0x12340000u + start.slot;
    probe.addresses[start.slot] = reinterpret_cast<uintptr_t>(&t_state);
    ++probe.ready;
    xplat_cond_broadcast(probe.changed);
    while (!probe.release) xplat_cond_wait(probe.changed, probe.mutex);
    probe.values[start.slot] = t_state.cpu.eax;
    xplat_mutex_unlock(probe.mutex);
    return 0;
}

void default_stop(const char* line) {
    std::fprintf(stderr, "%s\n", line);
    std::fflush(stderr);
    std::abort();
}
std::atomic<StopHandler> g_stop{&default_stop};

// Formats one stop line from up to two addresses and hands it to the handler.
void stop(const char* format, uint32_t a, uint32_t b = 0) {
    char line[256];
    std::snprintf(line, sizeof line, format, unsigned(a), unsigned(b));
    g_stop.load()(line);
}

void stop_kernel(const xkrnl::KernelExport& e, uint32_t caller) {
    char line[256];
    std::snprintf(line, sizeof line, "TRAP kernel %s (ordinal %u) called from 0x%08X: not implemented", e.name,
                  unsigned(e.ordinal), unsigned(caller));
    g_stop.load()(line);
}

}  // namespace

void install(const Options& options) {
    prepare_float_environment();
    g_saved_x87_ops = game::recomp::g_x87_ops;
    game::recomp::g_x87_ops = &portable_x87_ops();
    g_hooks = game::recomp::Hooks{};
    g_hooks.call_external = &call_external;
    g_hooks.timestamp = options.timestamp;
    game::recomp::set_hooks(&g_hooks);
    xkrnl::set_guest_caller(&call_guest);
}

void uninstall() {
    game::recomp::g_x87_ops = g_saved_x87_ops;
    xkrnl::set_guest_caller(nullptr);
    game::recomp::set_hooks(nullptr);
    t_state = ThreadState{};
}

bool check_thread_local_storage() {
    TlsProbe probe{xplat_mutex_create(), xplat_cond_create()};
    if (!probe.mutex || !probe.changed) {
        if (probe.changed) xplat_cond_destroy(probe.changed);
        if (probe.mutex) xplat_mutex_destroy(probe.mutex);
        return false;
    }
    TlsProbeStart starts[2]{{&probe, 0}, {&probe, 1}};
    xplat_thread* threads[2]{};
    unsigned created = 0;
    for (; created < 2; ++created) {
        threads[created] = xplat_thread_create(&run_tls_probe, &starts[created], 128u << 10, "native TLS check");
        if (!threads[created]) break;
    }
    xplat_mutex_lock(probe.mutex);
    while (probe.ready < created) xplat_cond_wait(probe.changed, probe.mutex);
    probe.release = true;
    xplat_cond_broadcast(probe.changed);
    xplat_mutex_unlock(probe.mutex);
    for (unsigned i = 0; i < created; ++i) xplat_thread_join(threads[i]);
    xplat_cond_destroy(probe.changed);
    xplat_mutex_destroy(probe.mutex);
    return created == 2 && probe.addresses[0] != probe.addresses[1] &&
           probe.addresses[0] != reinterpret_cast<uintptr_t>(&t_state) &&
           probe.addresses[1] != reinterpret_cast<uintptr_t>(&t_state) &&
           probe.values[0] == 0x12340000u && probe.values[1] == 0x12340001u;
}

void set_external(uint32_t address, xkrnl::NativeEntry entry) {
    std::lock_guard<std::mutex> guard(g_externals_lock);
    if (is_import_id(address))
        g_imports[address - kKernelImportBase] = entry;
    else
        g_externals[address] = entry;
}

void clear_externals() {
    std::lock_guard<std::mutex> guard(g_externals_lock);
    g_externals.clear();
    g_imports.fill(nullptr);
}

Cpu& thread_cpu() {
    if (!t_state.ready) {
        prepare_float_environment();
        const uint32_t esp = xkrnl::guest_stack_start();
        if (!esp) {
            // A host bug, not the game's: the kernel neither created nor adopted this thread. No handler can go on.
            stop("TRAP native: guest code called on a thread with no guest stack (KPCR 0x%08X)", xkrnl::current_kpcr());
            std::abort();
        }
        t_state.cpu = Cpu{};
        t_state.cpu.esp = esp;
        // fs:[0] is the KPCR's NT_TIB too (spec M14-D8), so both bases are the KPCR.
        t_state.cpu.fs_base = xkrnl::current_kpcr();
        t_state.cpu.tib_base = t_state.cpu.fs_base;
        t_state.ready = true;
    }
    return t_state.cpu;
}

Cpu& adopt_thread_cpu(uint32_t esp, uint32_t fs_base, uint32_t tib_base) {
    prepare_float_environment();
    t_state.cpu = Cpu{};
    t_state.cpu.esp = esp;
    t_state.cpu.fs_base = fs_base;
    t_state.cpu.tib_base = tib_base;
    t_state.ready = true;
    return t_state.cpu;
}

#if defined(__vita__) && defined(__arm__)
namespace {
// (TPIDRURO, Cpu address) pairs packed in one 64-bit word each, so a reader never sees half of a pair another thread
// is writing (LDREXD/STREXD: 64-bit atomics are lock-free on ARMv7-A). A miss asks thread_cpu() and fills the slot.
constexpr size_t kCpuCacheSlots = 64;
std::atomic<uint64_t> g_cpu_cache[kCpuCacheSlots];

uint32_t thread_register() {
    uint32_t value;
    asm volatile("mrc p15, 0, %0, c13, c0, 3" : "=r"(value));
    return value;
}
}  // namespace

namespace {
void forget_thread_cpu(const Cpu* cpu) {
    const uint64_t address = uint64_t(reinterpret_cast<uintptr_t>(cpu));
    for (std::atomic<uint64_t>& slot : g_cpu_cache) {
        uint64_t pair = slot.load(std::memory_order_acquire);
        if ((pair >> 32) == address) slot.compare_exchange_strong(pair, 0, std::memory_order_acq_rel);
    }
}
}  // namespace

Cpu& thread_cpu_fast() {
    const uint32_t key = thread_register();
    std::atomic<uint64_t>& slot = g_cpu_cache[(key >> 4) & (kCpuCacheSlots - 1)];
    const uint64_t pair = slot.load(std::memory_order_acquire);
    if (key != 0 && uint32_t(pair) == key) return *reinterpret_cast<Cpu*>(uintptr_t(pair >> 32));
    Cpu& c = thread_cpu();
    if (key != 0) slot.store((uint64_t(reinterpret_cast<uintptr_t>(&c)) << 32) | key, std::memory_order_release);
    return c;
}
#else
namespace {
void forget_thread_cpu(const Cpu*) {}
}  // namespace

Cpu& thread_cpu_fast() {
    return thread_cpu();
}
#endif

uint32_t call_guest(xmem::GuestAddr fn, const uint32_t* args, uint32_t count) {
    Cpu& c = thread_cpu();
    const uint32_t esp = c.esp;
    // The arguments right to left, then the return address, as a CALL leaves them (low addresses first: the return
    // address, then argument 0).
    for (uint32_t i = count; i-- > 0;) {
        c.esp -= 4;
        game::recomp::store32(c.esp, args[i]);
    }
    c.esp -= 4;
    game::recomp::store32(c.esp, kHostReturnAddress);
    // The routine starts with the registers the hybrid host's switch gives it (libs/xkrnl/src/x86/stack_switch.cpp,
    // xkrnl_call_on_guest_stack; spec M14-D10): EAX its own address and the others 0, not the translated caller's
    // values, which the routine's pushes and a guest entry's save area would leave on the guest stack where the
    // hybrid host leaves 0s. The caller's EBX, ESI, EDI and EBP come back afterwards, as on the hybrid host, where the
    // host function between keeps the guest's.
    const uint32_t ebx = c.ebx, esi = c.esi, edi = c.edi, ebp = c.ebp;
    c.eax = fn;
    c.ecx = c.edx = c.ebx = c.esi = c.edi = c.ebp = 0;
    game::recomp::call_indirect(c, fn);
    // A stdcall callee popped its arguments and a cdecl one left them; either way the caller's ESP comes back.
    c.esp = esp;
    c.ebx = ebx;
    c.esi = esi;
    c.edi = edi;
    c.ebp = ebp;
    return c.eax;
}

void call_external(Cpu& c, uint32_t target) {
    xkrnl::NativeEntry entry = nullptr;
    if (is_import_id(target)) {
        entry = g_imports[target - kKernelImportBase];
    } else {
        std::lock_guard<std::mutex> guard(g_externals_lock);
        const auto it = g_externals.find(target);
        if (it != g_externals.end()) entry = it->second;
    }
    if (!entry) {
        // [ESP] is the return address the call pushed (for a tail call, its caller's).
        const uint32_t caller = game::recomp::load32(c.esp);
        if (const xkrnl::KernelExport* e = kernel_import(target))
            stop_kernel(*e, caller);
        else
            stop("TRAP native: no translation and no host function at 0x%08X, called from 0x%08X", target, caller);
        return;
    }
    run_adapter(c, entry);
}

void set_stop_handler(StopHandler handler) {
    g_stop.store(handler ? handler : &default_stop);
}

}  // namespace native
