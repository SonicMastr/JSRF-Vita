#include "tracker.h"

#include <stdarg.h>
#include <stdio.h>

#include "fast_hash.h"

namespace jet2::device {

namespace {

constexpr unsigned MAX_LINES = 200;   // enough to see what goes wrong without filling the log

}  // namespace

void Tracker::log(const char * format, ...) {
    if (!log_ || lines_ >= MAX_LINES) return;
    lines_++;
    char line[240];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof line, format, args);
    va_end(args);
    log_(line);
}

// A mission's files are loaded into memory that was other things before.
void Tracker::forget_demotions_of_an_earlier_mission() {
    const uint32_t epoch = generations.epoch();
    if (epoch == demoted_epoch_) return;
    demoted_epoch_ = epoch;
    demoted_geometry_.clear();
    demoted_textures_.clear();
}

int Tracker::texture_check(uintptr_t data, size_t bytes, uint32_t & seen, Verify & verify, uint64_t sample,
                           uint64_t & sample_seen, bool has_texture) {
    forget_demotions_of_an_earlier_mission();
    const uint32_t now = generations.of(data);
    int why = TEXTURE_UNCHANGED;
    if (!has_texture || now != seen || demoted_textures_.contains(data)) {
        why = TEXTURE_WRITTEN;
        schedule.start(verify);
    } else if (sample != sample_seen || schedule.due(verify)) {   // written without notice, or its turn
        why = TEXTURE_VERIFY;
        counters.verify_bytes += bytes;
    }
    seen = now;
    sample_seen = sample;
    if (why != TEXTURE_UNCHANGED) counters.texture_bytes += bytes;
    return why;
}

bool Tracker::texture_needs_hash(int why, const void * data, size_t bytes, uint64_t & fast, bool has_texture) {
    if (why == TEXTURE_VERIFY && has_texture) {
        const uint64_t now = hash_bytes(data, bytes);
        const bool moved = now != fast;
        fast = now;
        return moved;
    }
    if (why != TEXTURE_UNCHANGED) fast = 0;
    return why != TEXTURE_UNCHANGED || !has_texture;
}

void Tracker::texture_hashed(int why, uintptr_t data, bool differs, unsigned width, unsigned height,
                             unsigned format) {
    if (why != TEXTURE_VERIFY || !differs) return;
    counters.unnoticed_textures++;
    demoted_textures_.insert(data);
    log("device: unnoticed change: texture data=%08lx %ux%u format %02x; hashed at every use from now",
        (unsigned long)data, width, height, format);
}

bool Tracker::geometry_demoted(uintptr_t vertex_base) {
    forget_demotions_of_an_earlier_mission();
    return demoted_geometry_.contains(vertex_base);
}

bool Tracker::geometry_due(Verify & verify) {
    verifying_ = schedule.due(verify);
    return verifying_;
}

bool Tracker::geometry_written_since(uint32_t index_now, uint32_t vertex_now, uint32_t & index_seen,
                                     uint32_t & vertex_seen) {
    if (index_now == index_seen && vertex_now == vertex_seen) return false;
    index_seen = index_now;
    vertex_seen = vertex_now;
    return true;
}

void Tracker::geometry_hashed(size_t index_bytes, size_t vertex_bytes) {
    counters.index_bytes += index_bytes;
    counters.vertex_bytes += vertex_bytes;
    if (verifying_) counters.verify_bytes += index_bytes + vertex_bytes;
    verifying_ = false;
}

void Tracker::geometry_changed(bool noted, uintptr_t vertex_base, unsigned stride, unsigned count, unsigned vertices,
                               const void * caller) {
    counters.dropped++;
    if (noted) return;
    forget_demotions_of_an_earlier_mission();
    counters.unnoticed_geometry++;
    demoted_geometry_.insert(vertex_base);
    log("device: unnoticed change: geometry vertex data=%08lx stride %u, %u indices, %u vertices, caller %08lx; never "
        "kept from now",
        (unsigned long)vertex_base, stride, count, vertices, (unsigned long)(uintptr_t)caller);
}

}  // namespace jet2::device
