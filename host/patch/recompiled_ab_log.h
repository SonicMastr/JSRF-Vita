#pragma once
// The write logs of the A/B comparisons whose translations are running (recompiled_ab.cpp, spec M13-D11).
//
// Comparisons nest: a row called while another's translation runs may be compared too (a function that never returns,
// the game's main loop, would otherwise hold off every other). Each level logs the writes made while it is the
// innermost, with the bytes they replaced, so that its translation can be undone before its original runs. An inner
// comparison runs its original as x86 code, which makes the outer one call out, so the outer is never compared with
// writes it did not log.
//
// A level that cannot be undone is given up and frees its log: one that logged more than the caps, and one around an
// inner level that kept its translation's effects (it called out, read the time stamp counter, or let other code run).
// Every reason an inner level keeps its effects is one its outer levels share (the counters they compare are global),
// so an outer level is never compared after an inner one kept its effects; giving it up says so without holding the
// inner log, which the main loop's level would otherwise collect from every call under it for the whole run.
#include <cstddef>
#include <cstdint>
#include <vector>

namespace host::patch {

class AbWriteLog {
public:
    // One write a translation made, with the bytes it replaced.
    struct Write {
        uint32_t address;
        uint32_t size;
        size_t old_at;   // offset of the old bytes in Level::old_bytes
    };
    struct Level {
        uint64_t calls_out = 0;   // game::hybrid::x86_calls() when it started: a level that has called out stops logging
        bool given_up = false;    // it cannot be undone, and holds no log
        std::vector<Write> writes;
        std::vector<uint8_t> old_bytes;
    };

    // A translation that has logged this much without calling out is not one a comparison can afford to undo. Each
    // level running holds at most this (the 32-bit host ran out of address space with logs of a few hundred MB).
    static constexpr size_t kMaxWrites = size_t(1) << 20;
    static constexpr size_t kMaxBytes = size_t(16) << 20;

    explicit AbWriteLog(size_t max_writes = kMaxWrites, size_t max_bytes = kMaxBytes)
        : max_writes_(max_writes), max_bytes_(max_bytes) {}

    bool empty() const { return levels_.empty(); }
    // A new innermost level; `calls_out` is game::hybrid::x86_calls() now.
    void begin(uint64_t calls_out);
    // Whether the innermost level still logs: it has not called out (`calls_now` is x86_calls() now) nor given up.
    bool logging(uint64_t calls_now) const;
    // Appends `size` old bytes of a write at `address` to the innermost level: a new write, or the next chunk of the
    // last one. Ignored once the level has given up.
    void append(uint32_t address, uint32_t size, const uint8_t* old, bool first_chunk);
    // Removes the innermost level and returns it.
    Level end();
    // The level just ended kept its translation's effects: the one around it, if any, cannot undo them and gives up.
    void keep_inner_effects();
    // The bytes the running levels' logs hold.
    size_t bytes_held() const;

private:
    static void give_up(Level& level);

    size_t max_writes_;
    size_t max_bytes_;
    std::vector<Level> levels_;
};

}  // namespace host::patch
