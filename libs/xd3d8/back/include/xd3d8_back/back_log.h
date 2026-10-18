#pragma once
// How the back logs (spec M18-D4.1 "Logging"). The back cannot include the kernel's log (its include fence), so it logs
// through this table of two functions, which the front sets:
//   - when the back runs on the front's thread (`inline`, `deferred`), they forward to xkrnl::warn_once and xkrnl::log
//     at once, as today's code did;
//   - in `thread` mode they post into the back's own once-set and message ring (back_messages.h), which the front empties
//     on its own thread, so the recorder never takes the kernel's or the log's locks.
// A message built from parts is formatted into a fixed buffer with std::snprintf before the call, never a std::string,
// so logging allocates nothing on the back's draw path.
#include <cstdint>

namespace xd3d8::detail {

struct BackLog {
    // xkrnl::warn_once's contract: the first time a (function, value) pair is seen, one warning naming both.
    void (*warn_once_fn)(void* ctx, const char* function, uint32_t value, const char* message) = nullptr;
    // One Info line.
    void (*info_fn)(void* ctx, const char* message) = nullptr;
    void* ctx = nullptr;

    void warn_once(const char* function, uint32_t value, const char* message) const {
        if (warn_once_fn) warn_once_fn(ctx, function, value, message);
    }
    void info(const char* message) const {
        if (info_fn) info_fn(ctx, message);
    }
};

}  // namespace xd3d8::detail
