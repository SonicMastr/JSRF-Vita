#include <xplat/xplat.h>

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <utility>

#include "io_file.h"
#include "host_threads.h"
#include "kernel_state.h"
#include "stack_blocks.h"
#include "state_storage.h"
#include "xkrnl/kernel.h"

namespace xkrnl {
namespace detail {
namespace {

std::atomic<KernelState*> g_current{nullptr};
std::atomic<uint64_t> g_next_generation{1};

// Room for the fake KPCRs, kernel objects, data exports and ExAllocatePool blocks of one game (spec M2 §4.4).
constexpr size_t kLowPoolCapacity = size_t(32) << 20;

// The low pool is the arena's first 32 MB, committed read/write/execute up front as before (plan ruling R1; spec M2
// §4.4: the Xbox CPU has no no-execute bit and ExAllocatePool memory comes from here).
uint8_t* carve_low_pool(GuestArena& arena) {
    const int rwx = XPLAT_VM_READ | XPLAT_VM_WRITE | XPLAT_VM_EXEC;
    if (!arena.reserve_at(arena.base(), kLowPoolCapacity, ArenaKind::Pool, rwx) ||
        !arena.commit(arena.base(), kLowPoolCapacity, rwx, ArenaKind::Pool)) {
        std::fprintf(stderr, "xkrnl: cannot place the %llu-byte kernel pool in the guest arena\n",
                     static_cast<unsigned long long>(kLowPoolCapacity));
        std::abort();
    }
    return reinterpret_cast<uint8_t*>(arena.base());
}

}  // namespace

ExitSignal::ExitSignal() : lock_(xplat_mutex_create()), changed_(xplat_cond_create()) {
    // Both can return NULL; nothing can wait for the guest without them, so stop loudly like LowPool does.
    if (!lock_ || !changed_) {
        std::fprintf(stderr, "xkrnl: cannot create the process-exit signal's mutex or condition variable\n");
        std::abort();
    }
}

ExitSignal::~ExitSignal() {
    xplat_cond_destroy(changed_);
    xplat_mutex_destroy(lock_);
}

void ExitSignal::request(ExitReason reason) {
    xplat_mutex_lock(lock_);
    if (!requested_) {
        requested_ = true;
        reason_ = reason;
        xplat_cond_broadcast(changed_);
    }
    xplat_mutex_unlock(lock_);
}

void ExitSignal::guest_thread_starting() {
    xplat_mutex_lock(lock_);
    ++live_threads_;
    xplat_mutex_unlock(lock_);
}

void ExitSignal::guest_thread_start_failed() {
    xplat_mutex_lock(lock_);
    --live_threads_;
    xplat_mutex_unlock(lock_);
}

void ExitSignal::guest_thread_exited() {
    // Everything happens in one critical section: once the count reaches 0 a destroying Kernel may free this object
    // (wait_until_no_guest_threads), so nothing may touch it after the unlock.
    xplat_mutex_lock(lock_);
    if (--live_threads_ == 0 && !requested_) {
        requested_ = true;
        reason_ = ExitReason::AllThreadsExited;
    }
    xplat_cond_broadcast(changed_);
    xplat_mutex_unlock(lock_);
}

void ExitSignal::wait_until_no_guest_threads() {
    xplat_mutex_lock(lock_);
    while (live_threads_ > 0) xplat_cond_wait(changed_, lock_);
    xplat_mutex_unlock(lock_);
}

ExitReason ExitSignal::wait() {
    xplat_mutex_lock(lock_);
    while (!requested_) xplat_cond_wait(changed_, lock_);
    const ExitReason reason = reason_;
    xplat_mutex_unlock(lock_);
    return reason;
}

bool ExitSignal::wait_for(uint64_t timeout_ns, ExitReason& reason) {
    xplat_mutex_lock(lock_);
    // One timed wait is enough: a caller that polls (the render loop) calls again, so a spurious wake-up only
    // returns early.
    if (!requested_ && timeout_ns > 0) xplat_cond_wait_timeout_ns(changed_, lock_, timeout_ns);
    const bool requested = requested_;
    reason = reason_;
    xplat_mutex_unlock(lock_);
    return requested;
}

KernelState::KernelState(Config c, HostHooks h, bool fixed_slot)
    : in_fixed_slot(fixed_slot),
      generation(g_next_generation.fetch_add(1)),
      boot_ns(xplat_monotonic_ns()),
      config(std::move(c)),
      hooks(h),
      arena_range(config.arena),
      arena(arena_range.base(), arena_range.size(), arena_range.backing()),
      pool(carve_low_pool(arena), kLowPoolCapacity),
      ob(pool),
      data(pool, ob),
      ns(config),
      threads(*this, pool),
      timers(*this) {
    // Object types whose bodies hold host-side C++ objects need a destroy procedure to run their destructors.
    ob.file_type.destroy = &destroy_file_object;
    ob.symbolic_link_type.destroy = &destroy_link_object;
    if (config.deterministic) {
        clock = std::make_unique<VirtualClock>(static_cast<volatile uint32_t*>(data.get(data_ordinal::KeTickCount)));
        token = std::make_unique<RunToken>(*this, config.paced);
        dispatcher.attach_token(token.get());
    }
}

KernelState::~KernelState() {
    // `token` is destroyed before `dispatcher` (members go in reverse order): leave no dangling pointer behind.
    dispatcher.attach_token(nullptr);
}

KernelState& state() {
    KernelState* s = g_current.load();
    if (!s) {
        std::fprintf(stderr, "xkrnl: a kernel function was called with no current kernel\n");
        std::abort();
    }
    return *s;
}

KernelState* state_or_null() {
    return g_current.load();
}

void log(LogLevel level, const char* format, ...) {
    KernelState* s = state_or_null();
    if (!s || !s->hooks.log) return;
    char line[512];
    va_list args;
    va_start(args, format);
    std::vsnprintf(line, sizeof line, format, args);
    va_end(args);
    s->hooks.log(level, line);
}

void warn_once(const char* function, uint32_t value, const char* what) {
    KernelState& k = state();
    {
        std::lock_guard<std::mutex> guard(k.warned_lock);
        if (!k.warned.insert({function, value}).second) return;
    }
    log(LogLevel::Warn, "%s: %s (value 0x%X)", function, what, value);
}

namespace {

// Calls the XBE entry point (through call_routine, spec M14-D6: on the guest stack when the thread has a stack block,
// spec M4b-D13).
void run_entry_point(ThreadContext& t) {
    call_routine(t.entry, nullptr, 0);
}

void run_entry_point_then_begin_exit(ThreadContext& t) {
    run_entry_point(t);
    log(LogLevel::Info, "XBE entry point returned");
    t.exit_hands_on_token = begin_thread_exit(t, 0);
}

// Host thread function of the entry thread: run the XBE entry, then count the thread as exited. The XBE entry
// creates the main game thread and returns (spec §4), so the guest normally keeps running after this.
int entry_thread_main(void* arg) {
    auto* t = static_cast<ThreadContext*>(arg);
    bind_current_thread(*t);
    record_current_stack(t->owner->stack_ranges, t->unique_id);   // spec M4b-D12
    t->owner->host_stacks.record_current(t->unique_id);   // M15-D5 host budget, full-width addresses
    if (KernelState& k = *t->owner; k.token) {   // spec M4b-D5: run only while holding the token
        k.dispatcher.lock();
        k.token->wait_for_turn_locked(*t);
        k.dispatcher.unlock();
    }
    log(LogLevel::Info, "calling XBE entry point 0x%08X", unsigned(t->entry));
    if (uses_stack_blocks(*t->owner)) {
        // Spec M4b-D13: the first half of the exit runs on the block, the second after leaving it.
        run_on_thread_stacks(*t, t->stack_bytes, &run_entry_point_then_begin_exit);
        complete_thread_exit(*t, t->exit_hands_on_token);
    } else {
        run_entry_point(*t);
        log(LogLevel::Info, "XBE entry point returned");
        finish_guest_thread(*t, 0);
    }
    return 0;
}

}  // namespace
}  // namespace detail

const char* describe(ExitReason reason) {
    switch (reason) {
        case ExitReason::AllThreadsExited: return "every guest thread exited";
        case ExitReason::ReturnToFirmware: return "the guest returned to the firmware (reboot or dashboard)";
        case ExitReason::Shutdown: return "the guest shut the console down";
    }
    return "unknown";
}

Kernel::Kernel(Config config, HostHooks hooks)
    : state_(detail::create_state(std::move(config), hooks)) {}

Kernel::~Kernel() {
    // Guest threads use the kernel's state until their last instruction in it (ExitSignal::guest_thread_exited), so
    // wait for them before anything is torn down or made non-current (they still call state() and log()).
    state_->exit.wait_until_no_guest_threads();
    // The service threads call state() and log() too (a DPC raises IRQL), so stop them before this kernel stops being
    // current. Guest threads are gone by now, so nothing is left that could be waiting for a timer.
    state_->ticks.stop();
    state_->timers.stop();
    detail::KernelState* self = state_.get();
    detail::g_current.compare_exchange_strong(self, nullptr);
}

void Kernel::make_current() {
    detail::g_current = state_.get();
}

bool Kernel::start_entry_thread(EntryPoint entry, uint32_t stack_size, std::string& err) {
    detail::KernelState& k = *state_;
    detail::ThreadContext* t = k.threads.create(detail::xapi_tls_size(k.config.tls));
    if (!t) {
        err = "cannot create a thread context (pool full, TLS too large, or no condition variable)";
        return false;
    }
    detail::init_tls_like_xapi(*t, k.config.tls);
    t->entry = entry;
    t->started = true;   // no start gate; set before the thread exists, so no lock is needed
    if (k.token) {
        // Spec M4b-D5: the entry thread joins before its host thread exists. The token is idle, so it holds it at once.
        k.dispatcher.lock();
        k.token->add_locked(*t, /*suspended=*/false);
        k.dispatcher.unlock();
    }
    k.exit.guest_thread_starting();
    t->stack_bytes = std::max(stack_size, detail::kMinStack);
    // Spec M18-D5: a guest thread like the others (it creates the game thread and then waits).
    xplat_thread* host_thread = detail::create_host_thread(&detail::entry_thread_main, t, detail::host_stack_bytes(*t),
                                                           "xbe entry", HostThreadRole::Guest, 0);
    if (!host_thread) {
        k.exit.guest_thread_start_failed();
        if (k.token) {
            k.dispatcher.lock();
            k.token->forget_locked(*t);
            k.dispatcher.unlock();
        }
        k.threads.destroy(t);
        err = "cannot create the entry thread";
        return false;
    }
    // Detached: the kernel tracks the thread's end itself (ExitSignal), and guest threads may end through
    // xplat_thread_exit, after which joining is not supported.
    xplat_thread_detach(host_thread);
    return true;
}

void Kernel::start_services() {
    // Deterministic mode starts neither thread: the virtual clock writes KeTickCount when it moves, and timers expire
    // and DPCs run on the thread that moves the clock (spec M4b-D4, D5).
    if (state_->clock) return;
    state_->ticks.start(*state_);
    state_->timers.start();
}

std::optional<uint64_t> Kernel::virtual_time_ns() const {
    if (!state_->clock) return std::nullopt;
    return state_->clock->now_ns();
}

std::optional<LockstepProgress> Kernel::lockstep_progress() const {
    if (!state_->token) return std::nullopt;
    const detail::TokenProgress p = state_->token->progress();
    return LockstepProgress{p.progress, p.handoffs, p.has_holder, p.pacing, p.holder_id, p.holder_host_thread};
}

std::optional<uint64_t> read_virtual_clock_ns() {
    detail::KernelState* k = detail::state_or_null();
    if (!k || !k->clock) return std::nullopt;
    return detail::read_virtual_ns(*k);
}

std::optional<uint64_t> virtual_clock_now_ns() {
    detail::KernelState* k = detail::state_or_null();
    if (!k || !k->clock) return std::nullopt;
    return k->clock->now_ns();
}

std::optional<uint64_t> token_handoffs() {
    detail::KernelState* k = detail::state_or_null();
    if (!k || !k->token) return std::nullopt;
    return k->token->progress().handoffs;
}

void* Kernel::data_export(uint32_t ordinal) {
    return state_->data.get(ordinal);
}

std::vector<MemoryRun> Kernel::committed_virtual_memory() const {
    std::vector<MemoryRun> runs;
    for (const detail::ArenaRun& r : state_->arena.committed_runs(detail::ArenaKind::Virtual))
        // The arena keeps host addresses (arena.h); the run is reported by its guest address (spec M14-D2).
        runs.push_back({xmem::guest(reinterpret_cast<const void*>(r.base)), uint32_t(r.size)});
    return runs;
}

std::vector<StackRange> Kernel::guest_stack_ranges() const {
    return state_->stack_ranges.snapshot();
}

std::vector<HostStackUsage> Kernel::host_stack_usage() const { return state_->host_stacks.snapshot(); }

ArenaUsage Kernel::arena_usage() const {
    const auto stats = state_->arena.stats();
    // The allocator's existing counters exclude the fixed pool (M4b); the budget must include its 32 MiB backing.
    return {stats.peak_reserved + detail::kLowPoolCapacity, stats.peak_committed + detail::kLowPoolCapacity,
            xmem::guest(reinterpret_cast<const void*>(state_->arena.base() + stats.peak_end_offset))};
}

ExitReason Kernel::wait_for_exit() {
    return state_->exit.wait();
}

std::optional<ExitReason> Kernel::wait_for_exit_for(uint64_t timeout_ns) {
    ExitReason reason;
    if (!state_->exit.wait_for(timeout_ns, reason)) return std::nullopt;
    return reason;
}

bool stack_switch_supported() {
    return detail::stack_switch_supported();
}

ThreadIdentity current_thread_identity() {
    return detail::current_thread_or_null();
}

void impersonate(ThreadIdentity identity) {
    // The context is the kernel's; the identity is only its address, handed back by the thread that owns it.
    detail::bind_current_thread(*static_cast<detail::ThreadContext*>(const_cast<void*>(identity)));
}

void end_impersonation() {
    detail::unbind_current_thread();
}

uint32_t guest_stack_start() {
    if (!detail::state_or_null()) return 0;
    // A host thread the kernel did not start is adopted here, like any that waits or enters a critical section.
    detail::ThreadContext& t = detail::current_thread();
    if (!t.stacks.block) {
        // No block yet: an adopted thread (the kernel's guest threads get theirs as they start).
        if (!t.adopted || !t.owner->config.guest_stack_blocks) return 0;
        detail::allocate_thread_stack_block(t, t.stack_bytes);
        detail::start_native_guest_stack(t);
    }
    return t.stacks.guest_start;
}

xmem::GuestAddr current_kpcr() {
    if (!detail::state_or_null()) return 0;
    return xmem::guest(detail::current_thread().kpcr);
}

uint32_t stack_switch_tls_offset() {
    return detail::stack_switch_tls_offset();
}

bool write_guest_entry_stub(uint8_t* code, const void* target) {
    return detail::write_guest_entry_stub(code, target);
}

bool on_guest_thread_stacks() {
    return detail::on_thread_stacks();
}

uint32_t call_guest(const void* fn, const uint32_t* args, uint32_t count) {
    return detail::call_guest(fn, args, count);
}

GuestRegs call_guest_regs(const void* fn, const uint32_t* args, uint32_t count, GuestRegs in) {
    return detail::call_guest_regs(fn, args, count, in);
}

bool guest_stack_below_entry(uint32_t* low, uint32_t* top) {
    return detail::guest_stack_below_entry(low, top);
}

}  // namespace xkrnl
