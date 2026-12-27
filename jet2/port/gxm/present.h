// The end of a frame: where the picture goes on the screen, which of the three display buffers is drawn next, and the
// display queue entry that shows it (Graphics Internals Guide 3.8). The flip itself is the queue's callback
// (present_vita.cpp), which libgxm runs on its own thread, pinned to CPU2 at initialisation.
#pragma once

#include <atomic>
#include <cstdint>

#include "gxm_calls.h"

namespace jet2::gxm {

// What the display callback adds up and the render thread's line takes (and zeroes).
struct FlipTimes {
    std::atomic<uint32_t> flips{0};
    // 32 bits hold the microseconds of a second many times over, and 64-bit atomics want a library here
    std::atomic<uint32_t> callback_us{0};   // in the callback
    std::atomic<uint32_t> queued_us{0};     // from sceGxmDisplayQueueAddEntry to the callback's return
};
FlipTimes& flip_times();

constexpr uint32_t kDisplayWidth = 960, kDisplayHeight = 544, kDisplayBuffers = 3;

// A colour buffer the display can show. Each has its own sync object, used everywhere the buffer is touched.
struct DisplayBuffer {
    ColourSurface* surface = nullptr;
    SyncObject* sync = nullptr;
    void* pixels = nullptr;
};

struct PictureRect {
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    bool covers_display = false;
};
// gpu.h EndFrame: the picture in the middle of the screen and black around it. It is scaled until it meets the screen's
// edges, its shape kept: the settings' 640x480 is 725x544 (Jet2's window would show it unscaled).
PictureRect picture_rect(uint32_t width, uint32_t height);

class Presenter {
public:
    explicit Presenter(const DisplayBuffer (&buffers)[kDisplayBuffers]);

    // The buffer the next frame is drawn into.
    const DisplayBuffer& drawing() const { return buffers_[back_]; }
    uint32_t drawing_index() const { return back_; }   // which of the three that is
    void mark_drawn() { drawn_ = true; }
    void set_vsync(bool on) { vsync_ = on; }
    // Queues the drawn buffer to be shown; blocks while the queue is full, which paces the render thread to the
    // display. False when nothing was drawn since the last call, or the queue refused.
    bool show();

private:
    DisplayBuffer buffers_[kDisplayBuffers];
    uint32_t front_ = kDisplayBuffers - 1, back_ = 0;
    bool drawn_ = false;
    bool vsync_ = true;
};

}  // namespace jet2::gxm
