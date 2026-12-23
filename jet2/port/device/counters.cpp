#include "counters.h"

#include <stdio.h>

namespace jet2::device {

bool Counters::end_frame(uint64_t now_us, char * line, size_t size) {
    if (!since_us_) {   // the first frame only starts the clock
        *this = Counters();
        since_us_ = now_us;
        return false;
    }
    frames++;
    const uint64_t elapsed = now_us - since_us_;
    if (elapsed < 1000000) return false;
    const double f = frames;
    snprintf(line, size,
             "device: %u frames, %.1f ms; per frame: draws %.0f (kept %.0f), draw calls %.2f ms (prepare %.2f, fetch "
             "%.2f, hash %.2f), hashed KB vertex %.0f index %.0f texture %.0f (verify %.0f), fetched %.0f KB; since the "
             "last line: dropped %u, unnoticed %u geometry %u textures",
             frames, elapsed / f / 1000, draws / f, kept / f, draw_us / f / 1000, prepare_us / f / 1000,
             fetch_us / f / 1000, hash_us / f / 1000, vertex_bytes / f / 1024, index_bytes / f / 1024,
             texture_bytes / f / 1024, verify_bytes / f / 1024, attribute_bytes / f / 1024, dropped,
             unnoticed_geometry, unnoticed_textures);
    *this = Counters();
    since_us_ = now_us;
    return true;
}

}  // namespace jet2::device
