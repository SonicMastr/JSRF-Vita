#include "route_run.h"

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <utility>

#include "route_steer.h"

namespace route {
namespace {

constexpr uint32_t TAP_PERIOD = 60;      // a tap a second
constexpr uint32_t LOG_PERIOD = 60;      // the position once a second while going
constexpr uint32_t WAIT_LOG_PERIOD = 600;   // a step that waits says every ten seconds where the game is
constexpr uint32_t STUCK_TICKS = 180;    // three seconds no nearer: something is in the way
constexpr float NEARER = 2.0f;           // by less than this the player has not moved nearer
constexpr uint32_t BACK_OFF_TICKS = 30;  // the way round: back off, then go aside with a jump
constexpr uint32_t ROUND_TICKS = 75;
constexpr uint32_t WANDER_LOOK = 30;     // wander: half a second, after which the player must have moved
constexpr float WANDER_MOVED = 8.0f;     // by this much, level with the floor: a skater goes far further
constexpr int WANDER_TURN = 0x5800;      // else turn this far (124 degrees: the turns do not retrace a square)
constexpr uint32_t JUMP_PERIOD = 240;    // and jump every four seconds

float distance(const Step & step, const Observation & seen) {
    return std::hypot(step.x - seen.x, step.z - seen.z);
}

void hold(const Button & button, Pad & pad) {
    pad.buttons |= button.bits;
    if (button.analog >= 0) pad.analog[button.analog] = 255;
}

bool mission_is(const Step & step, const Observation & seen) {
    return seen.has_mission && seen.chapter == step.chapter && seen.mission == step.mission;
}

bool in_control(const Observation & seen) { return seen.playing && seen.has_position; }

bool is_over(const Step & step, uint32_t elapsed, uint32_t away) {
    if (step.limit == 0) return false;
    return elapsed - away >= step.limit || elapsed >= step.limit + WAIT_LIMIT;
}

}  // namespace

Runner::Runner(std::vector<Step> steps, Log log, void * context, Requests requests)
    : steps_(std::move(steps)), log_(log), context_(context), requests_(requests) {}

void Runner::note(const Observation & seen, const char * format, ...) {
    char text[200], line[320];
    va_list arguments;
    va_start(arguments, format);
    std::vsnprintf(text, sizeof text, format, arguments);
    va_end(arguments);
    std::snprintf(line, sizeof line, "route: %s; chapter %d mission %d, at (%.1f %.1f %.1f), tick %u", text,
                  seen.chapter, seen.mission, seen.x, seen.y, seen.z, static_cast<unsigned>(seen.tick));
    log_(context_, line);
}

void Runner::begin(const Observation & seen) {
    const Step & step = steps_[at_];
    begun_ = true;
    start_ = seen.tick;
    away_ = 0;
    start_has_mission_ = seen.has_mission;
    start_chapter_ = seen.chapter;
    start_mission_ = seen.mission;
    tracking_ = false;
    going_round_ = false;
    hopped_ = false;
    headed_ = false;
    rounds_ = 0;
    note(seen, "step %d (line %d: %s) begun", static_cast<int>(at_) + 1, step.line, step.text.c_str());
}

void Runner::steer(const Step & step, const Observation & seen) {
    const float now = distance(step, seen);
    if (!tracking_) {
        tracking_ = true;
        best_ = now;
        progress_tick_ = seen.tick;
    }

    int heading = angle_of(step.x - seen.x, step.z - seen.z);
    if (going_round_) {
        const uint32_t into = seen.tick - round_start_;
        if (into < BACK_OFF_TICKS) {
            heading += 0x8000;
        } else if (into < ROUND_TICKS) {
            heading += rounds_ % 2 ? 0x4000 : -0x4000;   // to the right the first time, then to the left
            if (into < BACK_OFF_TICKS + PRESS_TICKS) pad_.analog[0] = 255;   // and jump
        } else {
            going_round_ = false;
            best_ = now;
            progress_tick_ = seen.tick;
        }
    } else if (now < best_ - NEARER) {
        best_ = now;
        progress_tick_ = seen.tick;
        hopped_ = false;
    } else if (seen.tick - progress_tick_ >= STUCK_TICKS) {
        progress_tick_ = seen.tick;
        if (!hopped_) {   // a kerb or a low ledge stops the skates, and a jump clears it: try that first
            hopped_ = true;
            hop_start_ = seen.tick;
            note(seen, "no nearer for %u ticks, %.1f to go: jumping at it", STUCK_TICKS, now);
        } else {
            going_round_ = true;
            round_start_ = seen.tick;
            rounds_++;
            heading += 0x8000;
            note(seen, "no nearer for %u ticks, %.1f to go: going round (try %d)", STUCK_TICKS, now, rounds_);
        }
    }
    if (hopped_ && !going_round_ && seen.tick - hop_start_ < PRESS_TICKS) pad_.analog[0] = 255;
    if (step.tap_every != 0 && (seen.tick - start_) % step.tap_every < PRESS_TICKS) hold(step.button, pad_);

    stick_at(pad_angle_for(heading, seen.view_yaw), pad_);
    if ((seen.tick - start_) % LOG_PERIOD == 0)
        note(seen, "going to (%.1f %.1f), %.1f to go, view %d", step.x, step.z, now, seen.view_yaw);
}

bool Runner::goto_done(const Step & step, const Observation & seen) {
    if (start_has_mission_ && seen.has_mission && (seen.chapter != start_chapter_ || seen.mission != start_mission_)) {
        note(seen, "the mission changed: an exit was taken");
        return true;
    }
    if (!in_control(seen) || !seen.has_camera) {
        tracking_ = false;   // a scene or a load: what has not moved has not failed to move
        going_round_ = false;
        hopped_ = false;
        if (seen.tick != start_) away_ += passed_;   // the loads' ticks run five times too fast to be a limit
        return false;
    }
    const bool high_enough = !step.has_height || (seen.y >= step.low && seen.y <= step.high);
    if (distance(step, seen) <= step.radius && high_enough) return true;
    if (seen.has_kept_yaw) return false;   // the stick is let go for this tick, which ends the kept yaw
    steer(step, seen);
    return false;
}

bool Runner::wander_done(const Step & step, const Observation & seen) {
    if (!in_control(seen) || !seen.has_camera) {
        tracking_ = false;   // what has not moved has not been held
        if (seen.tick != start_) away_ += passed_;
        return false;
    }
    const uint32_t played = seen.tick - start_ - away_;
    if (played >= step.ticks) return true;
    if (!headed_) {
        headed_ = true;
        heading_ = seen.view_yaw & 0xFFFF;   // forward, as the camera has it
    }
    if (!tracking_) {
        tracking_ = true;
        from_x_ = seen.x;
        from_z_ = seen.z;
        from_tick_ = seen.tick;
    } else if (seen.tick - from_tick_ >= WANDER_LOOK) {
        if (std::hypot(seen.x - from_x_, seen.z - from_z_) < WANDER_MOVED) {
            heading_ = (heading_ + WANDER_TURN) & 0xFFFF;
            note(seen, "held: turning to %d", heading_);
        }
        from_x_ = seen.x;
        from_z_ = seen.z;
        from_tick_ = seen.tick;
    }
    if (played % LOG_PERIOD == 0) note(seen, "wandering, %u of %u ticks, heading %d", played, step.ticks, heading_);
    if (seen.has_kept_yaw) return false;   // the stick is let go for this tick, which ends the kept yaw
    if (played % JUMP_PERIOD >= JUMP_PERIOD - PRESS_TICKS) pad_.analog[0] = 255;
    if (step.tap_every != 0 && played % step.tap_every < PRESS_TICKS) hold(step.button, pad_);
    stick_at(pad_angle_for(heading_, seen.view_yaw), pad_);
    return false;
}

bool Runner::step_done(const Step & step, const Observation & seen) {
    const uint32_t elapsed = seen.tick - start_;
    switch (step.kind) {
    case Kind::mission:
        return mission_is(step, seen);
    case Kind::playing:
        return in_control(seen);
    case Kind::pause:
        return elapsed >= step.ticks;
    case Kind::press:
        if (elapsed < step.ticks) hold(step.button, pad_);
        return elapsed > step.ticks;   // one tick with the button up, so that the next press is a new one
    case Kind::tap_until_mission:
    case Kind::tap_until_playing:
        if (step.kind == Kind::tap_until_mission ? mission_is(step, seen) : in_control(seen)) return true;
        if (elapsed % TAP_PERIOD < PRESS_TICKS) hold(step.button, pad_);
        return false;
    case Kind::go_to:
        return goto_done(step, seen);
    case Kind::wander:
        return wander_done(step, seen);
    case Kind::cans:
        return requests_.cans && requests_.cans(requests_.context, step.count);
    case Kind::place: {
        const float at[3] = {step.x, step.y, step.z};
        return requests_.place && requests_.place(requests_.context, at, step.angle);
    }
    case Kind::end:
        return true;
    }
    return true;
}

bool Runner::drive(const Observation & seen, Pad & pad) {
    if (over_) return false;
    if (have_tick_ && seen.tick == tick_) {
        pad = pad_;
        return true;
    }
    passed_ = have_tick_ ? seen.tick - tick_ : 0;
    have_tick_ = true;
    tick_ = seen.tick;
    pad_ = Pad();

    // A step that is done at once lets the next one start in the same tick.
    while (at_ < steps_.size()) {
        const Step & step = steps_[at_];
        if (!begun_) begin(seen);
        if (is_over(step, seen.tick - start_, away_)) {
            note(seen, "step %d (line %d) gave up after %u ticks; the route ends here", static_cast<int>(at_) + 1,
                 step.line, static_cast<unsigned>(seen.tick - start_));
            over_ = true;
            return false;
        }
        if (!step_done(step, seen)) {
            const bool waits = step.kind == Kind::mission || step.kind == Kind::playing ||
                               step.kind == Kind::tap_until_mission || step.kind == Kind::tap_until_playing;
            if (waits && seen.tick != start_ && (seen.tick - start_) % WAIT_LOG_PERIOD == 0)
                note(seen, "step %d still waiting", static_cast<int>(at_) + 1);
            break;
        }
        note(seen, "step %d done in %u ticks", static_cast<int>(at_) + 1, static_cast<unsigned>(seen.tick - start_));
        at_ = step.kind == Kind::end ? steps_.size() : at_ + 1;
        begun_ = false;
        pad_ = Pad();
    }
    if (at_ >= steps_.size()) {
        note(seen, "finished");
        over_ = true;
        return false;
    }
    pad = pad_;
    return true;
}

}  // namespace route
