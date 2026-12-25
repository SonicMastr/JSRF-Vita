// Decides, for the patched host/textures.cpp and host/device.cpp, what has to be hashed again: a resource whose
// generation changed (a call announced a write), whose sampled words changed, or whose verification turn has come. A
// turn is taken by the worker when there is one (verifier.h): the device layer's thread queues the resource, and
// hashes it itself only at its next use after the worker found it changed. One caught changed without an announcement
// is logged and demoted: a texture is then hashed at every use, as Jet2 does without write-watch, and a vertex buffer
// is never kept again. All calls but those on generations come from the device layer's thread: the device thread, or
// the game thread without one (calls/engine.h). The files of device/ mean that thread by the name.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <atomic>

#include "counters.h"
#include "generations.h"
#include "geometry_sample.h"
#include "verifier.h"
#include "verify.h"

namespace jet2::device {

// Why a texture is hashed (texture_check's answer, given back to texture_needs_hash and texture_hashed). A turn is its
// verification's; TEXTURE_VERIFY is a change suspected now, by its sampled words or by the worker.
enum TextureCheck : int { TEXTURE_UNCHANGED = 0, TEXTURE_WRITTEN = 1, TEXTURE_VERIFY = 2, TEXTURE_TURN = 3 };

// The resources the worker found changed, to be hashed here at their next use. Small: when it is full the oldest is
// dropped, so that resources that are not used again do not keep later ones out. A dropped one is found again at its
// next turn.
class Suspects {
public:
    static constexpr unsigned SIZE = 32;

    // Once a key: a mesh drawn many times a frame is reported by each of its looks.
    void add(const void * key) {
        if (contains(key)) return;
        if (count_ == SIZE) drop(0);
        keys_[count_++] = key;
    }
    bool contains(const void * key) const {
        for (unsigned at = 0; at < count_; at++)
            if (keys_[at] == key) return true;
        return false;
    }
    // True when key is among them, which it then no longer is.
    bool take(const void * key) {
        for (unsigned at = 0; at < count_; at++)
            if (keys_[at] == key) {
                drop(at);
                return true;
            }
        return false;
    }

private:
    // Keeps the others in the order they came.
    void drop(unsigned at) {
        for (--count_; at < count_; at++) keys_[at] = keys_[at + 1];
    }

    const void * keys_[SIZE] = {};
    unsigned count_ = 0;
};

class Tracker {
public:
    using Log = void (*)(const char * line);
    explicit Tracker(Log log) : log_(log) {}

    Generations generations;
    Schedule schedule;
    Counters counters;
    Verifier * verifier = nullptr;   // the worker's queue; none: every turn is hashed here
    void (*wake)() = nullptr;        // wakes the worker during a frame (look_later); none: at the frame's end only
    static constexpr unsigned LOOKS_A_WAKE = 256;

    // The end of a frame: the schedule's clock, and what the worker found.
    void next_frame();
    // True while the worker found the resource of this Verify changed and it has not been hashed here yet.
    bool suspected(const Verify & verify) const { return suspects_.contains(&verify); }
    // A draw found a change itself: geometry_due has it hashed at its next call.
    void suspect(const Verify & verify) { suspects_.add(&verify); }
    // The count of announced writes (hooks.h raises it after the generation): generation_memo.h reads it.
    std::atomic<uint32_t> announced{0};
    // True when a job was queued since the last call: the worker is then to be woken.
    bool queued_since_last_ask() {
        const bool queued = queued_;
        queued_ = false;
        return queued;
    }

    // Textures, once a frame for each and again after a write. seen is the generation of the texture's memory and
    // sample_seen its sampled words (sample_bytes) as they were at the last call; sample is those words now.
    int texture_check(uintptr_t data, size_t bytes, uint32_t & seen, Verify & verify, uint64_t sample,
                      uint64_t & sample_seen, bool has_texture);
    // After texture_check: true when the texture is to be hashed now and compared with the host texture's. At a turn or
    // a suspicion the faster hash_bytes decides: fast is what it gave when last made, 0 after a write, when there is
    // nothing to compare with. A turn with something to compare with goes to the worker.
    bool texture_needs_hash(int why, const void * data, size_t bytes, Verify & verify, uint64_t & fast,
                            bool has_texture);
    // differs: the hash is not the one the host texture was made from.
    void texture_hashed(int why, uintptr_t data, bool differs, unsigned width, unsigned height, unsigned format);

    // Kept geometry, by the base address of its vertex buffer.
    bool geometry_demoted(uintptr_t vertex_base);
    void geometry_started(Verify & verify) { schedule.start(verify); }
    // True when a kept draw's data is to be hashed now: the worker found it changed, or its turn has come and there
    // is no worker. vertices and indices (empty without indices) are what the entry was made from.
    bool geometry_due(Verify & verify, const Range & vertices, const Range & indices, uintptr_t vertex_base);
    // A kept draw's sample, left to the worker (verifier.h Look), which reports a changed word as it reports a changed
    // hash: the draw's next use hashes it (geometry_due). So a write no call announced is drawn stale for one frame
    // more than when the draw looks itself (two for a draw of the frame's last few hundred), on top of the four uses a
    // change of a single word may take (geometry_sample.h), and a draw from the kept table looks only every second
    // frame (KeptTable::looks_in). False when the caller has to look itself: no worker, no room, or a buffer under four
    // bytes. generation: of vertex_base, as read for this use.
    bool look_later(GeometrySample & samples, const Verify & verify, const Range & vertices, const Range & indices,
                    uintptr_t vertex_base, uint32_t generation) {
        return look_later(samples.words(), samples.next_place(), verify, vertices, indices, vertex_base, generation);
    }
    // The same for words kept apart from the place read next (kept_table.h).
    bool look_later(const GeometrySample::Words & words, uint8_t & next, const Verify & verify, const Range & vertices,
                    const Range & indices, uintptr_t vertex_base, uint32_t generation);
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
    void queue(Resource kind, Verify & verify, uintptr_t base, const Range & first, const Range & second);
    void log(const char * format, ...) __attribute__((format(printf, 2, 3)));

    Log log_;
    Demoted demoted_geometry_, demoted_textures_;
    Suspects suspects_;
    bool queued_ = false;
    unsigned looks_ = 0;   // noted since the last wake
    uint32_t demoted_epoch_ = 0;
    unsigned lines_ = 0;
    bool verifying_ = false;   // the next geometry_hashed is a verification
};

}  // namespace jet2::device
