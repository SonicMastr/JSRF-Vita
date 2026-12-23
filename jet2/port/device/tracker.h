// Decides, for the patched host/textures.cpp and host/device.cpp, what has to be hashed again: a resource whose
// generation changed (a call announced a write), whose sampled words changed, or whose verification turn has come. One
// caught changed without an announcement is logged and demoted: a texture is then hashed at every use, as Jet2 does without write-watch, and a
// vertex buffer is never kept again. All calls but those on generations come from the game thread.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "counters.h"
#include "generations.h"
#include "verify.h"

namespace jet2::device {

// Why a texture is hashed (texture_check's answer, given back to texture_hashed).
enum TextureCheck : int { TEXTURE_UNCHANGED = 0, TEXTURE_WRITTEN = 1, TEXTURE_VERIFY = 2 };

class Tracker {
public:
    using Log = void (*)(const char * line);
    explicit Tracker(Log log) : log_(log) {}

    Generations generations;
    Schedule schedule;
    Counters counters;

    // The end of a frame: the schedule's clock.
    void next_frame() { schedule.next_frame(); }

    // Textures, once a frame for each and again after a write. seen is the generation of the texture's memory and
    // sample_seen its sampled words (sample_bytes) as they were at the last call; sample is those words now.
    int texture_check(uintptr_t data, size_t bytes, uint32_t & seen, Verify & verify, uint64_t sample,
                      uint64_t & sample_seen, bool has_texture);
    // After texture_check: true when Jet2's own hash of the texture is to be made. At a verification turn the faster
    // hash_bytes decides (Jet2's costs about twice as much, and names HD replacements, so it stays): fast is what it
    // gave at the last turn, 0 after a write, when there is nothing to compare with.
    bool texture_needs_hash(int why, const void * data, size_t bytes, uint64_t & fast, bool has_texture);
    // differs: the hash is not the one the host texture was made from.
    void texture_hashed(int why, uintptr_t data, bool differs, unsigned width, unsigned height, unsigned format);

    // Kept geometry, by the base address of its vertex buffer.
    bool geometry_demoted(uintptr_t vertex_base);
    void geometry_started(Verify & verify) { schedule.start(verify); }
    bool geometry_due(Verify & verify);
    // For a draw not kept yet: true when a resource of it was written since it was last drawn, so hashing it now would
    // be of no use. The generations seen are updated.
    bool geometry_written_since(uint32_t index_now, uint32_t vertex_now, uint32_t & index_seen,
                                uint32_t & vertex_seen);
    void geometry_hashed(size_t index_bytes, size_t vertex_bytes);
    // A kept draw's data is not what it was made from. noted: its generations had changed too.
    void geometry_changed(bool noted, uintptr_t vertex_base, unsigned stride, unsigned count, unsigned vertices,
                          const void * caller);

private:
    void forget_demotions_of_an_earlier_mission();
    void log(const char * format, ...) __attribute__((format(printf, 2, 3)));

    Log log_;
    Demoted demoted_geometry_, demoted_textures_;
    uint32_t demoted_epoch_ = 0;
    unsigned lines_ = 0;
    bool verifying_ = false;   // the next geometry_hashed is a verification
};

}  // namespace jet2::device
