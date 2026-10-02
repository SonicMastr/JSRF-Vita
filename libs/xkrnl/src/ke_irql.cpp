// IRQL (spec M2 §4.2). The current IRQL is the Irql byte of the thread's fake KPCR (fs:[0x24]), which guest code
// reads directly (GetLastError at 0x00146401). The Xbox has one CPU, so a thread at DISPATCH_LEVEL or above cannot be
// preempted by another thread, and XAPI relies on that as a lock. The host reproduces it with one global recursive
// "dispatch lock", held from the moment a thread raises to DISPATCH_LEVEL until it drops below it again.
#include <cstdio>
#include <cstdlib>

#include "kernel_state.h"
#include "xkrnl/functions.h"
#include "xkrnl/kpcr.h"

namespace xkrnl {
namespace detail {

KIRQL raise_irql(ThreadContext& t, KIRQL new_irql) {
    KernelState& k = state();
    const KIRQL old = t.kpcr[kpcr_off::Irql];
    if (new_irql < old) log(LogLevel::Error, "KfRaiseIrql to %u from the higher IRQL %u", new_irql, old);
    if (old < DISPATCH_LEVEL && new_irql >= DISPATCH_LEVEL) {
        // Lock order (spec M2-R6): the dispatch lock is always taken before the dispatcher lock, never after.
        if (k.dispatcher.held_by_current_thread()) {
            std::fprintf(stderr, "xkrnl: raising to DISPATCH_LEVEL while holding the dispatcher lock\n");
            std::abort();
        }
        k.dispatch_lock.lock();
    }
    t.kpcr[kpcr_off::Irql] = new_irql;
    return old;
}

void lower_irql(ThreadContext& t, KIRQL new_irql) {
    const KIRQL old = t.kpcr[kpcr_off::Irql];
    if (new_irql > old) log(LogLevel::Error, "KfLowerIrql to %u from the lower IRQL %u", new_irql, old);
    t.kpcr[kpcr_off::Irql] = new_irql;
    if (old >= DISPATCH_LEVEL && new_irql < DISPATCH_LEVEL) state().dispatch_lock.unlock();
}

}  // namespace detail

KIRQL XFASTCALL KfRaiseIrql(KIRQL NewIrql) {
    return detail::raise_irql(detail::current_thread(), NewIrql);
}

void XFASTCALL KfLowerIrql(KIRQL NewIrql) {
    detail::lower_irql(detail::current_thread(), NewIrql);
}

KIRQL XBOXAPI KeRaiseIrqlToDpcLevel() {
    return detail::raise_irql(detail::current_thread(), DISPATCH_LEVEL);
}

}  // namespace xkrnl
