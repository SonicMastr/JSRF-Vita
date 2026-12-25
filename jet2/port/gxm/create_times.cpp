#include "create_times.h"

#include <cstdio>

#ifdef __vita__
#include <psp2/kernel/processmgr.h>
#else
#include <chrono>
#endif

namespace jet2::gxm {

uint64_t create_clock_us() {
#ifdef __vita__
    // newlib's steady_clock is a system call of 7 us, and each creation reads the time four times
    return sceKernelGetProcessTimeWide();
#else
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
                                     std::chrono::steady_clock::now().time_since_epoch())
                                     .count());
#endif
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

bool GeometryTimes::report(char* line, size_t size) {
    if (meshes == 0) return false;
    const uint64_t total = scan_us + staging_us + rest_us;
    std::snprintf(line, size, "gxm: geometry created %u in %.1f ms: scans %.1f, staging copy %.1f, rest %.1f",
                  static_cast<unsigned>(meshes), total / 1000.0, scan_us / 1000.0, staging_us / 1000.0,
                  rest_us / 1000.0);
    *this = GeometryTimes();
    return true;
}

bool ShaderTimes::report(char* line, size_t size) {
    if (shaders == 0) return false;
    const uint64_t total = source_us + find_us + facts_us + rest_us;
    std::snprintf(line, size, "gxm: shaders met %u in %.1f ms: writing the source %.1f, finding it %.1f, facts %.1f, rest %.1f",
                  static_cast<unsigned>(shaders), total / 1000.0, source_us / 1000.0, find_us / 1000.0,
                  facts_us / 1000.0, rest_us / 1000.0);
    *this = ShaderTimes();
    return true;
}

bool ScanTimes::report(char* line, size_t size) {
    if (jobs == 0 && at_once == 0) return false;
    std::snprintf(line, size,
                  "gxm: scans on the worker: %u jobs, %llu bytes, %.1f ms, at most %u frames to publication, %u "
                  "scanned at once",
                  static_cast<unsigned>(jobs), static_cast<unsigned long long>(bytes), us / 1000.0,
                  static_cast<unsigned>(most_frames), static_cast<unsigned>(at_once));
    *this = ScanTimes();
    return true;
}

CreateTimes& create_times() {
    static CreateTimes times;
    return times;
}

ShaderTimes& shader_times() {
    static ShaderTimes times;
    return times;
}

}  // namespace jet2::gxm
