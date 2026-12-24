// The words of a kept draw's vertices and indices that are read at every use, so that a buffer rewritten whole with
// no call's notice is seen at once, long before its turn to be hashed (verify.h).
//
// Four places in each buffer: the first and last words and those a third and two thirds in. A use reads one place
// of each buffer, the next use the next place: nothing else on the device thread touches a kept draw's buffers, so
// each word read is a cache miss, and reading all eight at every use cost 0.57 ms a frame for 400 kept draws (CPU
// capture m30j-cpu, DrawKept by line: jet2.out/opt/device-results-2026-12-22.md). A write that changes every sampled
// word is still seen at the next use; one that changes a single sampled word, within four uses.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace jet2::device {

class GeometrySample {
public:
    static constexpr unsigned kPlaces = 4;

    // What take() read, in one line of the Vita's memory: the kept table keeps these apart from the place read next.
    struct alignas(32) Words {
        uint32_t vertex[kPlaces] = {}, index[kPlaces] = {};
    };

    GeometrySample() = default;
    GeometrySample(const Words & words, uint8_t next) : words_(words), next_(next) {}
    const Words & words() const { return words_; }
    uint8_t & next_place() { return next_; }
    uint8_t next_place() const { return next_; }

    // The offset of word `which` in a buffer of `bytes`: 0, a third in, two thirds in (both a multiple of four) and
    // the last four bytes. A buffer under four bytes is read whole, from its start, at every place.
    static size_t place(size_t bytes, unsigned which) {
        if (bytes < 4) return 0;
        const size_t last = bytes - 4;
        if (which == 0) return 0;
        if (which >= kPlaces - 1) return last;
        const size_t at = (bytes * which / 3) & ~size_t(3);
        return at < last ? at : last;
    }

    // Reads every place of both buffers: the buffers as they are now are what the draw was kept from.
    // indices is null for a draw without.
    void take(const void * vertices, size_t vertex_bytes, const void * indices, size_t index_bytes) {
        for (unsigned which = 0; which < kPlaces; which++) {
            words_.vertex[which] = word(vertices, vertex_bytes, which);
            words_.index[which] = indices ? word(indices, index_bytes, which) : 0;
        }
    }

    // Reads every place of both buffers. False when a word is not what take() read.
    bool same_at_every_place(const void * vertices, size_t vertex_bytes, const void * indices,
                             size_t index_bytes) const {
        uint32_t differs = 0;
        for (unsigned which = 0; which < kPlaces; which++) {
            differs |= word(vertices, vertex_bytes, which) ^ words_.vertex[which];
            if (indices) differs |= word(indices, index_bytes, which) ^ words_.index[which];
        }
        return !differs;
    }

    // Reads the next place of each buffer. False when a word there is not what take() read.
    bool same_at_next_place(const void * vertices, size_t vertex_bytes, const void * indices, size_t index_bytes) {
        return same_next(words_, next_, vertices, vertex_bytes, indices, index_bytes);
    }
    static bool same_next(const Words & words, uint8_t & next, const void * vertices, size_t vertex_bytes,
                          const void * indices, size_t index_bytes) {
        const unsigned which = next++ % kPlaces;
        if (word(vertices, vertex_bytes, which) != words.vertex[which]) return false;
        return !indices || word(indices, index_bytes, which) == words.index[which];
    }

    // Gives the place last taken to the next use again, to look at it once more.
    void rewind() { next_--; }

    // The next place of each buffer for a reader elsewhere (verifier.h Look): where its words are and what take() read
    // there. The place is taken, as same_at_next_place takes it. False, with nothing taken, for a buffer under four
    // bytes, which a reader of words would read past.
    static bool next_of(const Words & words, uint8_t & next, const void * vertices, size_t vertex_bytes,
                        const void * indices, size_t index_bytes, const void *& vertex, const void *& index,
                        uint32_t & vertex_was, uint32_t & index_was) {
        if (vertex_bytes < 4 || (indices && index_bytes < 4)) return false;
        const unsigned which = next++ % kPlaces;
        vertex = static_cast<const uint8_t *>(vertices) + place(vertex_bytes, which);
        vertex_was = words.vertex[which];
        index = indices ? static_cast<const uint8_t *>(indices) + place(index_bytes, which) : nullptr;
        index_was = words.index[which];
        return true;
    }

private:
    static uint32_t word(const void * data, size_t bytes, unsigned which) {
        uint32_t value = 0;
        memcpy(&value, static_cast<const uint8_t *>(data) + place(bytes, which), bytes < 4 ? bytes : 4);
        return value;
    }

    Words words_;
    uint8_t next_ = 0;   // the place the next use reads (modulo kPlaces)
};

}  // namespace jet2::device
