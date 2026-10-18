#pragma once
// Everything one kernel instance owns (spec M2 §3.1, §4). Guest-callable functions reach it through state().
#include <xplat/xplat.h>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "arena.h"
#include "data_exports.h"
#include "io_namespace.h"
#include "ke_dispatcher.h"
#include "ke_timer_dpc.h"
#include "low_pool.h"
#include "ob.h"
#include "run_token.h"
#include "stack_ranges.h"
#include "thread_context.h"
#include "time_util.h"
#include "virtual_clock.h"
#include "xkrnl/kernel.h"

namespace xkrnl::detail {

// The process-exit signal (spec M2 §3.1) that Kernel::wait_for_exit() blocks on. It is raised by the first exit
// request, or when the last guest thread exits.
class ExitSignal {
public:
    ExitSignal();
    ~ExitSignal();
    ExitSignal(const ExitSignal&) = delete;
    ExitSignal& operator=(const ExitSignal&) = delete;

    void request(ExitReason reason);    // the first request wins; later ones are ignored
    // Counted before the host thread is started, so the count cannot reach zero while a thread is being created.
    void guest_thread_starting();
    void guest_thread_start_failed();   // undoes guest_thread_starting() without counting an exit
    void guest_thread_exited();         // the last one requests AllThreadsExited; the thread's last kernel access
    // Blocks until every counted guest thread has called guest_thread_exited(). Unlike wait(), usable any number of
    // times and independent of exit requests. ~Kernel uses it.
    void wait_until_no_guest_threads();
    ExitReason wait();
    // Like wait(), but gives up after timeout_ns (0 = only look). True, with `reason` set, if exit was requested.
    bool wait_for(uint64_t timeout_ns, ExitReason& reason);

private:
    xplat_mutex* lock_;
    xplat_cond* changed_;
    bool requested_ = false;
    ExitReason reason_ = ExitReason::AllThreadsExited;
    int live_threads_ = 0;
};

struct KernelState {
    // in_fixed_slot: the object was placement-constructed in the host's state slot (Config::state_slot,
    // src/state_storage.cpp).
    KernelState(Config config, HostHooks hooks, bool in_fixed_slot = false);
    // The dispatcher keeps a pointer to `token`, which is destroyed before it: the destructor body clears that pointer.
    ~KernelState();
    KernelState(const KernelState&) = delete;
    KernelState& operator=(const KernelState&) = delete;

    const bool in_fixed_slot;
    // Tells this kernel apart from earlier ones that lived at the same address (see current_thread_or_null).
    const uint64_t generation;
    // xplat_monotonic_ns() when the kernel was created: interrupt time counts from here (src/ke_time.cpp).
    const uint64_t boot_ns;
    const Config config;
    const HostHooks hooks;
    // The guest arena (spec M4b-D2): its range, the allocator over it, and the low pool carved out of its first 32 MB
    // (plan ruling R1). Members are constructed in this order, and everything after the pool allocates from it. The
    // thread manager comes after the object manager because thread objects are objects (spec M2 §4.1, §4.3); it is
    // destroyed first.
    ArenaReservation arena_range;
    GuestArena arena;
    LowPool pool;
    ObjectManager ob;
    Dispatcher dispatcher;
    // Held by whichever thread is at DISPATCH_LEVEL or above (src/ke_irql.cpp).
    std::recursive_mutex dispatch_lock;
    DataExports data;
    Namespace ns;   // the devices and \?? links (spec M2 §4.5)
    ExitSignal exit;
    ThreadManager threads;
    // Every guest thread's host stack range (spec M4b-D12).
    StackRanges stack_ranges;
    HostStacks host_stacks;
    // Service threads (Kernel::start_services). Declared after `threads` so they are destroyed (stopped) first:
    // the timer/DPC thread uses a thread context.
    TimerQueue timers;
    TickCounter ticks;
    // (function, value) pairs warn_once has already logged.
    std::mutex warned_lock;
    std::set<std::pair<std::string, uint32_t>> warned;
    // HalRegisterShutdownNotification registrations (src/hal.cpp).
    std::mutex shutdown_lock;
    std::vector<PVOID> shutdown_registrations;
    // Deterministic mode only (spec M4b-D4); null in normal mode, which is how every time function tells the modes
    // apart. `clock` and `token` are declared last, so they are destroyed first, after ~Kernel has waited for every
    // guest thread.
    std::unique_ptr<VirtualClock> clock;
    // Deterministic mode only (spec M4b-D5); null in normal mode. The dispatcher holds a pointer to it (cleared in
    // ~KernelState, since the dispatcher outlives it).
    std::unique_ptr<RunToken> token;
};

KernelState& state();           // the current kernel; aborts the process if there is none
KernelState* state_or_null();
// The host stack a guest thread's host thread gets: its guest stack's size, at least Config::host_thread_stack_bytes
// (spec M14-D8).
inline uint32_t host_stack_bytes(const ThreadContext& t) {
    return std::max(t.stack_bytes, state().config.host_thread_stack_bytes);
}
// printf-style; one line to the host's log hook. GCC and Clang check every call's arguments against its format.
#if defined(__GNUC__)
__attribute__((format(printf, 2, 3)))
#endif
void log(LogLevel level, const char* format, ...);

// Raise or lower `t`'s IRQL, taking or releasing the dispatch lock when crossing DISPATCH_LEVEL (src/ke_irql.cpp).
// Checked NT builds bugcheck on a "raise" that lowers or a "lower" that raises (IRQL_NOT_GREATER_OR_EQUAL,
// IRQL_NOT_LESS_OR_EQUAL). The host aborts with a message in every build, because either would leave the dispatch
// lock taken or released the wrong number of times.
KIRQL raise_irql(ThreadContext& t, KIRQL new_irql);
void lower_irql(ThreadContext& t, KIRQL new_irql);
// The rules above as predicates, so tests can check them without killing the test process.
bool is_valid_raise(KIRQL current, KIRQL target);
bool is_valid_lower(KIRQL current, KIRQL target);

// An implemented function met something it does not support (M2-D7: a flag or information class, which then
// returns STATUS_NOT_IMPLEMENTED; or a request it can only partly honor). Logs a warning once per (function, value),
// so the log shows every gap without repeating it. `what` says what was not supported and what happens instead.
void warn_once(const char* function, uint32_t value, const char* what);

}  // namespace xkrnl::detail
