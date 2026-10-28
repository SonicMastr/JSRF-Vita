#include "pacing/stall_watch.h"

namespace host::pacing {

bool StallWatch::update(uint64_t now_ns, std::optional<uint32_t> tick) {
    if (!tick) {
        watching_ = false;   // no game yet: nothing to watch
        reports_ = 0;
        return false;
    }
    if (!watching_ || *tick != tick_) {
        watching_ = true;
        tick_ = *tick;
        since_ns_ = now_ns;
        reports_ = 0;
        return false;
    }
    if (reports_ >= kMaxReports) return false;
    // The first report at the threshold, the next ones one repeat interval apart.
    const uint64_t due = threshold_ns_ + uint64_t(reports_) * repeat_ns_;
    if (now_ns - since_ns_ < due) return false;
    ++reports_;
    return true;
}

}  // namespace host::pacing
