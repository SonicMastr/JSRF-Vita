// What the game thread spends in each actor class and each named part of the frame (env JET2_ACTOR_TIMES=1). The
// game's traversals of its actors, and a few calls outside them, are wrapped in scopes (game_hooks.h); a scope's time
// is its own without the scopes inside it, split into the device layer's draw calls and the rest, with the timer's
// cost taken out. Plain C++ so it is tested on the PC (tests/profile); actor_times_vita.cpp gives it the clock.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace jet2::profile {

enum Phase : uint8_t { OTHER, UPDATE, DRAW, PHASES };

class ActorTimes {
public:
    static constexpr int DEPTH = 32;    // scopes inside one another; deeper ones are charged to the last
    static constexpr int SLOTS = 1024;  // (phase, class or name) pairs; the game has some 200 actor classes
    static constexpr int SHOWN = 20;    // classes printed a phase

    struct Entry {
        const void * key;   // a vtable, or a name
        bool named, used, phase_scope;
        Phase phase;
        uint32_t calls, draws;
        int64_t self_us;     // signed: each time is a whole microsecond, a difference may fall below zero
        uint64_t device_us;
        uint64_t self_overhead_ns, device_overhead_ns;   // the timer's own cost within the two
        uint32_t frame, frame_us;   // its time in that frame, draw calls and the timer's cost included
    };

    // A clock read, and an empty scope as the scope around it sees it: taken out of the times reported.
    void set_costs(uint32_t read_ns, uint32_t scope_ns) { read_ns_ = read_ns; scope_ns_ = scope_ns; }

    void enter(const void * key, bool named, uint32_t now_us);
    void leave(uint32_t now_us);
    // A whole phase of a tick, named: the scopes inside are its classes, its own time what no scope inside took.
    void enter_phase(Phase phase, const char * name, uint32_t now_us);
    void leave_phase(uint32_t now_us);   // closes what is still open inside it; nothing without a phase
    // A draw call of the device layer, of us microseconds, made inside the innermost scope.
    void device_draw(uint32_t us);

    // No report each second: a line for each frame of us or more instead, of the scopes that took its time. A second's
    // means do not show one frame of 45 ms. 0: the reports again.
    void only_late(uint32_t us) { late_us_ = us; }

    // At each present. True when a second has passed: print() has had the report and the counts restart.
    bool end_frame(uint32_t now_us, void (*print)(const char * line, void * context), void * context);
    void reset();

    const Entry * find(Phase phase, const void * key) const;
    const Entry * find(Phase phase, const char * name) const;   // a named scope, by its text
    const Entry * phase_entry(Phase phase) const;
    int depth() const { return depth_; }

    // The class's name, from the RTTI beside its vtable (the Itanium ABI: the word before the first slot).
    static const char * class_name(const void * vtable);

private:
    struct Open {
        Entry * entry;
        uint32_t start_us, child_us, children, device_us, draws;
    };

    Entry * lookup(Phase phase, const void * key, bool named);
    void push(Entry * entry, uint32_t now_us);
    void report(void (*print)(const char *, void *), void * context);
    void report_late(uint32_t length_us, void (*print)(const char *, void *), void * context) const;

    Entry entries_[SLOTS] = {};
    Open open_[DEPTH] = {};
    int depth_ = 0, beyond_ = 0;   // beyond_: scopes entered deeper than DEPTH, not timed
    Phase phase_ = OTHER;
    uint32_t read_ns_ = 0, scope_ns_ = 0;
    uint32_t frames_ = 0, since_us_ = 0, last_us_ = 0, dropped_ = 0;
    uint32_t late_us_ = 0, frame_ = 1;   // frame_: counts the presents, never reset; an entry's 0 is no frame
    bool running_ = false;
};

}  // namespace jet2::profile
