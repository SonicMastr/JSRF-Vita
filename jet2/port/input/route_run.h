// The step machine: walks a route's steps, one read of the pad a tick, from what the game is seen to be doing. It knows
// nothing of the game beyond Observation, so the PC tests walk it with a made-up player.
#pragma once
#include <cstdint>
#include <vector>

#include "route_file.h"
#include "route_pad.h"

namespace route {

// What the game shows at a tick's pad read.
struct Observation {
    uint32_t tick = 0;               // the logic's ticks so far: the route's only clock
    bool has_mission = false;
    int chapter = 0, mission = 0;    // of the mission that runs
    bool playing = false;            // a camera up and no menu
    bool has_position = false;
    float x = 0, y = 0, z = 0;
    bool has_camera = false;
    int view_yaw = 0;                // the camera's look, a heading of the world
    bool has_kept_yaw = false;       // the camera holds an older yaw for the stick: let go to end it
};

// What a route asks of the game beside the pad. Each is false while the game has no player for it: the step asks again
// at the next tick.
struct Requests {
    bool (*cans)(void * context, int count) = nullptr;
    bool (*place)(void * context, const float * at, int angle) = nullptr;   // at: x, y, z
    void * context = nullptr;
};

class Runner {
public:
    using Log = void (*)(void * context, const char * line);

    Runner(std::vector<Step> steps, Log log, void * context, Requests requests = {});

    // The pad of this tick, written over `pad`; false (and `pad` left alone) once the route is over: at its end, or
    // when a step gave up.
    bool drive(const Observation & seen, Pad & pad);

private:
    // Whether the current step is done; while it is not, `pad_` is what to hold.
    bool step_done(const Step & step, const Observation & seen);
    bool goto_done(const Step & step, const Observation & seen);
    bool wander_done(const Step & step, const Observation & seen);
    void steer(const Step & step, const Observation & seen);
    void begin(const Observation & seen);
    void note(const Observation & seen, const char * format, ...);

    std::vector<Step> steps_;
    Log log_;
    void * context_;
    Requests requests_;
    size_t at_ = 0;
    bool begun_ = false;
    bool over_ = false;
    bool have_tick_ = false;
    uint32_t tick_ = 0;              // of the pad last made
    Pad pad_ = {};                   // that pad
    uint32_t passed_ = 0;            // ticks between that pad and the one before
    uint32_t start_ = 0;             // the tick the step began
    uint32_t away_ = 0;              // goto, wander: the ticks since then without control, which do not count
    int start_chapter_ = 0, start_mission_ = 0;
    bool start_has_mission_ = false;
    // goto: the nearest the player has been, when that was, and what is being tried to get past what stops him: a jump
    // first, then a way round
    float best_ = 0;
    uint32_t progress_tick_ = 0;
    bool tracking_ = false;
    bool hopped_ = false;
    uint32_t hop_start_ = 0;
    bool going_round_ = false;
    uint32_t round_start_ = 0;
    int rounds_ = 0;
    // wander: the heading it skates on, and where the player was when the last half second of control began
    bool headed_ = false;
    int heading_ = 0;
    float from_x_ = 0, from_z_ = 0;
    uint32_t from_tick_ = 0;
};

}  // namespace route
