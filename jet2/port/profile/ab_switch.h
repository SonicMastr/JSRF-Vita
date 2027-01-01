// Speed switches: a faster way of doing something that a run can turn off, or have turned on and off all along, so that
// one run on the Vita compares the two in the same scene (JET2_AB). Only for changes that draw and compute the same
// either way, at every moment: the switch may turn between any two frames, on every thread at its own time. The one
// exception is JET2_GXM_MSAA (gxm/msaa.h), which changes the picture's edges: turning it is how its cost is measured,
// and it is read once a frame.
//
//     static jet2::ab::Switch fast_rows("JET2_FAST_ROWS");   // on unless the environment says JET2_FAST_ROWS=0
//     if (fast_rows.on()) ...                                // one load; read it once per draw or per call at most
//
//   JET2_<NAME>=0|1        fixed for the run
//   JET2_AB=<NAME>[,...]   these change together every JET2_AB_SECONDS (default 3), and the log says each change:
//                          "ab: on" or "ab: off". tools/razor/ab_lines.py compares the lines of the two halves.
#pragma once

#include <atomic>
#include <cstdint>

namespace jet2::ab {

class Switch {
public:
    // A static object: it joins the list of all switches and reads nothing yet (the environment is set up later).
    explicit Switch(const char* name, bool on = true);
    bool on() const { return on_.load(std::memory_order_relaxed); }
    const char* name() const { return name_; }
    // Whether this run can have it on at some time: its own variable or its default says so, or JET2_AB lists it. It
    // reads the environment itself, so it answers before start() did: for what is made once, at the program's start.
    bool can_be_on() const;

private:
    friend void start(void (*log)(const char*));
    friend void frame_end(uint64_t now_us);
    const char* name_;
    const bool default_;
    std::atomic<bool> on_;
    bool alternates_ = false;
    Switch* next_;
};

// Reads the environment; log gets a line for every switch that is not at its default.
void start(void (*log)(const char*));

// Once a frame, from one thread: the time to change them is looked at here.
void frame_end(uint64_t now_us);

}  // namespace jet2::ab
