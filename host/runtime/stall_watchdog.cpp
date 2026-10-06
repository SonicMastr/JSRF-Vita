#include "runtime/stall_watchdog.h"

#include <windows.h>
// dbghelp.h must come after windows.h.
#include <dbghelp.h>
#include <xplat/xplat.h>

#include "log.h"
#include "runtime/crash.h"

namespace host::runtime {

bool StallLogic::stalled(uint64_t frames, uint64_t now_ns) {
    if (frames == 0) return false;
    if (frames != last_frames_) {
        last_frames_ = frames;
        since_ns_ = now_ns;
        reported_ = false;
        return false;
    }
    if (reported_ || now_ns - since_ns_ < limit_ns_) return false;
    reported_ = true;
    return true;
}

std::string format_stall_line(uint64_t last_frame, uint64_t seconds, const std::string& dump) {
    return "stall: no frame presented for " + std::to_string(seconds) + " s after frame " + std::to_string(last_frame) +
           "; minidump " + dump;
}

namespace {

struct Watchdog {
    std::function<uint64_t()> frames;
    std::filesystem::path dump_dir;
    StallLogic logic;
    unsigned dumps = 0;
};

// Writes a dump of this process from the watchdog's thread: the stalled threads keep their stacks, which is the
// evidence. MiniDumpWithThreadInfo adds each thread's times and start address to the stacks MiniDumpNormal holds.
std::string write_stall_dump(Watchdog& w) {
    // The process id keeps one session's dumps apart from another's in the same log folder.
    const std::filesystem::path path = w.dump_dir / ("jsrf-stall-" + std::to_string(GetCurrentProcessId()) + "-" +
                                                     std::to_string(++w.dumps) + ".dmp");
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return "(cannot create " + path.string() + ")";
    const auto type = MINIDUMP_TYPE(MiniDumpNormal | MiniDumpWithThreadInfo);
    lock_dbghelp(true);   // DbgHelp is single-threaded; the crash filter takes the same lock (crash.h)
    const BOOL ok = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), f, type, nullptr, nullptr, nullptr);
    unlock_dbghelp();
    CloseHandle(f);
    return ok ? path.string() : "(MiniDumpWriteDump failed for " + path.string() + ")";
}

int watchdog_main(void* arg) {
    Watchdog& w = *static_cast<Watchdog*>(arg);
    for (;;) {
        xplat_sleep_ns(kStallPollNs);
        const uint64_t frames = w.frames();
        if (!w.logic.stalled(frames, xplat_monotonic_ns())) continue;
        const std::string dump = write_stall_dump(w);
        log::write(log::Level::Error, "%s",
                   format_stall_line(frames, kStallLimitNs / 1'000'000'000, dump).c_str());
        log::flush();
    }
}

}  // namespace

void start_stall_watchdog(std::function<uint64_t()> frames, std::filesystem::path dump_dir) {
    // Never freed: the thread runs until the process ends.
    auto* w = new Watchdog{std::move(frames), std::move(dump_dir), StallLogic(), 0};
    xplat_thread* thread = xplat_thread_create(&watchdog_main, w, 0, "stall watchdog");
    if (thread) xplat_thread_detach(thread);
    else log::write(log::Level::Warn, "stall watchdog: cannot start its thread; a stall would leave no dump");
}

}  // namespace host::runtime
