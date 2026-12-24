#include "create_times.h"

#include <chrono>
#include <cstdio>

namespace jet2::gxm {

uint64_t create_clock_us() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
                                     std::chrono::steady_clock::now().time_since_epoch())
                                     .count());
}

bool CreateTimes::report(char* line, size_t size) {
    if (textures == 0) return false;
    const uint64_t total = convert_us + alpha_us + staging_us + rest_us;
    std::snprintf(line, size,
                  "gxm: textures created %u in %.1f ms: unswizzle and convert %.1f, alpha scan and grid %.1f, staging "
                  "copy %.1f, rest %.1f",
                  static_cast<unsigned>(textures), total / 1000.0, convert_us / 1000.0, alpha_us / 1000.0,
                  staging_us / 1000.0, rest_us / 1000.0);
    *this = CreateTimes();
    return true;
}

CreateTimes& create_times() {
    static CreateTimes times;
    return times;
}

}  // namespace jet2::gxm
