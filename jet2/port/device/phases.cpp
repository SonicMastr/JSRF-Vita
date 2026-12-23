#include "phases.h"

#include <stdio.h>

namespace jet2::device {

void Phases::first_draw(uint64_t now_us) {
    if (!waiting_) return;
    waiting_ = false;
    draw_start_ = now_us;
}

void Phases::present_begin(uint64_t now_us) { present_start_ = now_us; }

bool Phases::present_end(uint64_t now_us, char * line, size_t size) {
    if (began_) {
        const uint64_t draw_from = waiting_ ? present_start_ : draw_start_;   // a frame without a draw is all update
        update_us_ += draw_from - frame_start_;
        draw_us_ += present_start_ - draw_from;
        present_us_ += now_us - present_start_;
        frames_++;
    } else {
        began_ = true;
        since_ = now_us;
        ticks_ = 0;   // the ticks before the clock started belong to no line
    }
    frame_start_ = now_us;
    waiting_ = true;
    if (now_us - since_ < 1000000 || !frames_) return false;
    snprintf(line, size,
             "frame phases: %u frames, %u ticks, a frame: update %.1f ms, draw %.1f ms, present %.1f ms", frames_,
             ticks_, update_us_ / 1000.0 / frames_, draw_us_ / 1000.0 / frames_, present_us_ / 1000.0 / frames_);
    update_us_ = draw_us_ = present_us_ = 0;
    frames_ = ticks_ = 0;
    since_ = now_us;
    return true;
}

}  // namespace jet2::device
