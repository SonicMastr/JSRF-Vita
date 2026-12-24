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
    const double scale = sampled_draws ? double(draws) / sampled_draws / f / 1000 : 0;   // of a sampled time, to ms
    const int length = snprintf(line, size,
             "device: %u frames, %.1f ms; per frame: draws %.0f (kept %.0f), draw calls %.2f ms (prepare %.2f, fetch "
             "%.2f, hash %.2f, texture create %.2f), hashed KB vertex %.0f index %.0f texture %.0f (verify %.0f here, "
             "%.0f off thread), fetched %.0f KB; since the last line: dropped %u, unnoticed %u geometry %u textures, "
             "worker: %u suspects, %u voided by a release, %u queue full",
             frames, elapsed / f / 1000, draws / f, kept / f, draw_us * scale + (hash_us + create_us) / f / 1000,
             prepare_us * scale, fetch_us * scale, hash_us / f / 1000, create_us / f / 1000, vertex_bytes / f / 1024,
             index_bytes / f / 1024, texture_bytes / f / 1024, verify_bytes / f / 1024,
             verified_off_thread / f / 1024, attribute_bytes / f / 1024, dropped, unnoticed_geometry,
             unnoticed_textures, suspects, released, queue_full);
    if (length > 0 && static_cast<size_t>(length) < size) {
        const uint32_t(&made)[kCensusParts] = prepare_census.made;
        snprintf(line + length, size - length,
                 "; prepared %.0f, made again: pixel key %.0f, pixel constants %.0f, samplers %.0f, fixed state %.0f, "
                 "geometry %.0f, vertex data %.0f",
                 prepare_census.prepared / f, made[kCensusPixelKey] / f, made[kCensusPixelConstants] / f,
                 made[kCensusSamplers] / f, made[kCensusFixedState] / f, made[kCensusGeometry] / f,
                 made[kCensusDefaults] / f);
    }
    *this = Counters();
    since_us_ = now_us;
    return true;
}

}  // namespace jet2::device
