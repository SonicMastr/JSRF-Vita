// When the GPU finished each scene. Every scene ends with a vertex and a fragment notification; one thread for each
// waits for them in order and notes the time (the fragment pipeline works on one scene while the vertex pipeline works
// on the next, so one thread waiting for both would note the second late). Once a second the render thread turns the
// finished scenes into one line for each place in the frame.
//
// A scene's GPU time in a pipeline is from the later of its sceGxmEndScene and that pipeline's finishing of the scene
// before, to its own notification: what the pipeline could have been doing for it.
//
// Threads: prepare, submitted and report are the render thread's; wait_vertex and wait_fragment each have one thread.
#pragma once

#include <atomic>
#include <cstdint>

#include "gxm_calls.h"
#include "wake.h"

namespace jet2::gxm {

// What a scene was, for the line.
struct SceneInfo {
    uint16_t width = 0, height = 0;
    bool display = false;          // the picture drawn into a display buffer
    uint8_t colour_format = 0;     // gpu::Format; meaningless without a colour target
    bool colour = false, depth = false;
    bool depth_load = false, depth_store = false;
    bool colour_clear = false, depth_clear = false;   // a clear quad was drawn first
    uint8_t samples = 1;                              // a pixel (msaa.h)
    uint32_t draws = 0, vertices = 0, indices = 0;
};

// A scene whose fragment notification is the frame's own word (its value only grows, so waiting for the very value
// could miss it) is looked at from time to time instead. How long the waiter sleeps before its next look, `waited_us`
// after the scene went to the GPU, when the shared scene before took `expected_us` from there to its end: half of what
// is left of that time, at most kLongestPollUs, and kFinestPollUs once less than twice that is left or the time has
// passed. A frame's last scene takes about as long as the last frame's did, so it is stamped within the finest step of
// its end in a handful of looks; a look every kFinestPollUs was 80 of them a frame, 1.3 ms of core 2 at a priority
// above the render thread's (Razor capture m30k-cpu). A scene that ends sooner than the one before is stamped late by
// at most half the difference, and the next one's steps start from that stamp.
constexpr uint32_t kFinestPollUs = 200;
constexpr uint32_t kLongestPollUs = 8000;
constexpr uint32_t shared_poll_us(uint64_t waited_us, uint64_t expected_us) {
    const uint64_t half_left = expected_us > waited_us ? (expected_us - waited_us) / 2 : 0;
    return half_left <= kFinestPollUs ? kFinestPollUs
                                      : half_left >= kLongestPollUs ? kLongestPollUs : static_cast<uint32_t>(half_left);
}

class SceneTimes {
public:
    static constexpr uint32_t kJobs = 64;              // scenes that may be with the GPU
    static constexpr uint32_t kWords = 2 * kJobs;      // of libgxm's notification region
    static constexpr uint32_t kPlaces = 8;             // scenes of a frame told apart; later ones share the last
    enum Stage { kVertex, kFragment, kStages };

    // `words`: kWords of the notification region. The wake signals count to at most one.
    SceneTimes(volatile uint32_t* words, WakeSignal& vertex_wake, WakeSignal& fragment_wake);

    // The notifications the next sceGxmEndScene is to write. False when every job is still unreported: that scene is
    // then not timed. `fragment` non-null replaces the fragment notification with the caller's own (the frame's end).
    bool prepare(Notification& vertex, Notification& fragment, const Notification* own_fragment = nullptr);
    // After the sceGxmEndScene that used prepare's notifications. `place`: the scene's index in its frame.
    void submitted(const SceneInfo& info, uint32_t place);

    // A waiter thread's body: returns once stopped with nothing left to wait for.
    void wait_stage(Stage stage);
    void stop();

    // The mean, in microseconds, of the vertex jobs of a frame's scenes, over every kMeanFrames frames, is written to
    // `mean_us` (relaxed) once those frames are collected: the recording half reads it (run_pass.h). Before the first
    // submitted().
    static constexpr uint32_t kMeanFrames = 30;
    void publish_vertex_job(std::atomic<uint32_t>* mean_us) { vertex_job_ = mean_us; }

    // Writes the lines of the scenes finished since the last call, one for each place in the frame.
    void report(void (*log)(void* context, const char* line), void* context);

private:
    struct Job {
        SceneInfo info;
        uint32_t place = 0;
        Notification notification[kStages] = {};
        bool shared_fragment = false;   // the frame's own word, which a later frame writes again: its value only grows
        uint64_t submit_us = 0;
        uint64_t done_us[kStages] = {};
    };
    struct Sum {
        uint32_t scenes = 0;
        uint64_t gpu_us[kStages] = {}, latency_us[kStages] = {};
        uint64_t draws = 0, vertices = 0, indices = 0;
        SceneInfo last;
    };
    void collect();

    volatile uint32_t* words_;
    WakeSignal* wake_[kStages];
    Job jobs_[kJobs];
    std::atomic<uint32_t> published_{0};           // jobs handed to the waiters, counted from the start
    std::atomic<uint32_t> waited_[kStages]{};      // jobs each waiter has stamped
    std::atomic<bool> stopping_{false};
    uint32_t reported_ = 0;                        // jobs collected
    uint32_t serial_ = 0;                          // of the notifications' values
    uint64_t previous_us_[kStages] = {};
    uint64_t shared_took_us_ = 0;                  // the fragment waiter's: the shared scene before, submit to end
    std::atomic<uint32_t>* vertex_job_ = nullptr;   // publish_vertex_job
    uint64_t mean_us_ = 0;                          // the vertex jobs of the frames since the last published mean
    uint32_t mean_frames_ = 0;                      // of them that are complete
    bool mean_begun_ = false;                       // a frame's first scene has been seen
    Sum sums_[kPlaces];
    uint32_t untimed_ = 0;
};

}  // namespace jet2::gxm
