#include "present.h"

namespace jet2::gxm {

FlipTimes& flip_times() {
    static FlipTimes times;
    return times;
}

PictureRect picture_rect(uint32_t width, uint32_t height) {
    PictureRect rect;
    if (width == 0 || height == 0) return rect;
    uint32_t shown_width = kDisplayWidth, shown_height = kDisplayHeight;
    if (width * kDisplayHeight >= height * kDisplayWidth) shown_height = height * kDisplayWidth / width;
    else shown_width = width * kDisplayHeight / height;
    rect.x0 = static_cast<float>((kDisplayWidth - shown_width) / 2);
    rect.y0 = static_cast<float>((kDisplayHeight - shown_height) / 2);
    rect.x1 = rect.x0 + static_cast<float>(shown_width);
    rect.y1 = rect.y0 + static_cast<float>(shown_height);
    rect.covers_display = shown_width == kDisplayWidth && shown_height == kDisplayHeight;
    return rect;
}

Presenter::Presenter(const DisplayBuffer (&buffers)[kDisplayBuffers]) {
    for (uint32_t i = 0; i < kDisplayBuffers; ++i) buffers_[i] = buffers[i];
}

bool Presenter::show() {
    if (!drawn_) return false;
    drawn_ = false;
    const DisplayEntry entry{buffers_[back_].pixels, vsync_ ? 1u : 0u, calls::now_us()};
    if (calls::display_queue_add(buffers_[front_].sync, buffers_[back_].sync, &entry) < 0) return false;
    front_ = back_;
    back_ = (back_ + 1) % kDisplayBuffers;
    return true;
}

}  // namespace jet2::gxm
