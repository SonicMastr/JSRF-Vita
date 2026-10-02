#pragma once
// Everything one kernel instance owns (spec M2 §3.1, §4). Guest-callable functions reach it through state().
#include <xplat/xplat.h>

#include <cstdint>

#include "low_pool.h"
#include "thread_context.h"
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
    void guest_thread_exited();         // the last one requests AllThreadsExited
    ExitReason wait();

private:
    xplat_mutex* lock_;
    xplat_cond* changed_;
    bool requested_ = false;
    ExitReason reason_ = ExitReason::AllThreadsExited;
    int live_threads_ = 0;
};

struct KernelState {
    KernelState(Config config, HostHooks hooks);
    KernelState(const KernelState&) = delete;
    KernelState& operator=(const KernelState&) = delete;

    // Tells this kernel apart from earlier ones that lived at the same address (see current_thread_or_null).
    const uint64_t generation;
    const Config config;
    const HostHooks hooks;
    // Members are constructed in this order, and everything after the pool allocates from it.
    LowPool pool;
    ExitSignal exit;
    ThreadManager threads;
};

KernelState& state();           // the current kernel; aborts the process if there is none
KernelState* state_or_null();
// printf-style; one line to the host's log hook.
void log(LogLevel level, const char* format, ...);

}  // namespace xkrnl::detail
