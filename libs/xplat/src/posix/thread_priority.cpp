// Why this is per-OS: see src/win32/thread_priority.cpp. On POSIX a thread's nice value can be lowered by anyone but
// raised only with privileges, so the priority boost of spec M18-D4.6 could not work there both ways; Linux runs the
// recorder at the default priority and this accepts the call and changes nothing (spec M18-D5: "on POSIX it does
// nothing").
#include "common/thread_handle.h"

namespace xplat::detail {

int set_thread_priority_by_id(uint64_t, xplat_placement) {
    return 1;
}

}  // namespace xplat::detail
