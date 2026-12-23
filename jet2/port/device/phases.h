// The game thread's frame in three parts, printed once a second (env JET2_FRAME_PHASES=1): from the end of a present to
// the frame's first draw (the game's update), from there to the next present (the game walking its scene and the
// device layer under it), and the present itself (the copy to the front buffer, pacing and the swap). The line also says
// how many ticks of the game's logic the second held, which is the game's speed (60 ticks a second) beside the frames.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace jet2::device {

class Phases {
public:
    // Every draw of a frame after the first is ignored: ask before reading the clock.
    bool waiting_for_draw() const { return waiting_; }
    void first_draw(uint64_t now_us);
    void present_begin(uint64_t now_us);
    // A tick of the game's logic, drawn or not.
    void tick() { ticks_++; }
    // True when a second has gone by: line then holds the averages a frame since the last one.
    bool present_end(uint64_t now_us, char * line, size_t size);

private:
    bool waiting_ = false, began_ = false;
    uint64_t frame_start_ = 0, draw_start_ = 0, present_start_ = 0, since_ = 0;
    uint64_t update_us_ = 0, draw_us_ = 0, present_us_ = 0;
    uint32_t frames_ = 0, ticks_ = 0;
};

}  // namespace jet2::device
