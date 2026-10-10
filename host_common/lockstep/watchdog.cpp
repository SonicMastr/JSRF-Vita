#include "lockstep/watchdog.h"

#include <xplat/xplat.h>

#include <cstdio>

#include "log.h"

namespace host::lockstep {
namespace {

struct WatchdogContext {
    xkrnl::Kernel* kernel;
    const symbols::SymbolDb* symbols;
    EndProcess end_process;
};

int watchdog_main(void* arg) {
    const auto* context = static_cast<const WatchdogContext*>(arg);
    WatchdogLogic logic;
    for (;;) {
        xplat_sleep_ns(kWatchdogPollNs);
        const std::optional<xkrnl::LockstepProgress> p = context->kernel->lockstep_progress();
        if (!p || !logic.stuck(*p, xplat_monotonic_ns())) continue;
        uint64_t pc = 0;
        xplat_thread_sample_pc(p->holder_host_thread, &pc);   // 0 if it cannot be read
        const uint32_t eip = uint32_t(pc);
        log::write(log::Level::Error, "%s",
                   format_stuck_line(p->holder_id, eip, context->symbols->describe(eip)).c_str());
        context->end_process(4, "lockstep: stopped by the watchdog (exit code 4)");
    }
}

}  // namespace

bool WatchdogLogic::stuck(const xkrnl::LockstepProgress& p, uint64_t now_ns) {
    if (!seen_ || p.progress != last_progress_ || !p.has_holder || p.pacing) {
        seen_ = true;
        last_progress_ = p.progress;
        since_ns_ = now_ns;
        return false;
    }
    return now_ns - since_ns_ >= limit_ns_;
}

std::string format_stuck_line(uint32_t thread_id, uint32_t eip, const std::string& symbol) {
    char text[200];
    std::snprintf(text, sizeof text, "lockstep: token held by thread %u for %u s at EIP 0x%08X [%s]", thread_id,
                  unsigned(kWatchdogLimitNs / 1'000'000'000), eip, symbol.c_str());
    return text;
}

void start_watchdog(xkrnl::Kernel& kernel, const symbols::SymbolDb& symbols, EndProcess end_process) {
    // Never freed: the thread runs until the process ends (like the host runtime, HostRuntime::create).
    auto* context = new WatchdogContext{&kernel, &symbols, end_process};
    xplat_thread* thread = xplat_thread_create(&watchdog_main, context, 0, "lockstep watchdog");
    if (thread) xplat_thread_detach(thread);
    else log::write(log::Level::Warn, "lockstep: cannot start the watchdog thread; a stuck token would hang silently");
}

}  // namespace host::lockstep
