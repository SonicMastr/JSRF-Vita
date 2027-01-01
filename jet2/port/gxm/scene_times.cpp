#include "scene_times.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <thread>

#include "errors.h"

namespace jet2::gxm {

SceneTimes::SceneTimes(volatile uint32_t* words, WakeSignal& vertex_wake, WakeSignal& fragment_wake)
    : words_(words), wake_{&vertex_wake, &fragment_wake} {
    for (uint32_t i = 0; i < kWords; ++i) words_[i] = 0;
}

bool SceneTimes::prepare(Notification& vertex, Notification& fragment, const Notification* own_fragment) {
    collect();
    const uint32_t next = published_.load(std::memory_order_relaxed);
    if (next - reported_ >= kJobs) {
        ++untimed_;
        return false;
    }
    Job& job = jobs_[next % kJobs];
    const uint32_t value = ++serial_;   // never 0, and never the value the word holds
    job.notification[kVertex] = {words_ + next % kJobs * 2, value};
    job.shared_fragment = own_fragment != nullptr;
    job.notification[kFragment] = own_fragment != nullptr ? *own_fragment
                                                          : Notification{words_ + next % kJobs * 2 + 1, value};
    vertex = job.notification[kVertex];
    fragment = job.notification[kFragment];
    return true;
}

void SceneTimes::submitted(const SceneInfo& info, uint32_t place) {
    const uint32_t next = published_.load(std::memory_order_relaxed);
    Job& job = jobs_[next % kJobs];
    job.info = info;
    job.place = std::min(place, kPlaces - 1);
    job.submit_us = calls::now_us();
    published_.store(next + 1, std::memory_order_release);
    for (WakeSignal* wake : wake_) wake->post();
}

void SceneTimes::wait_stage(Stage stage) {
    for (;;) {
        const uint32_t next = waited_[stage].load(std::memory_order_relaxed);
        if (next == published_.load(std::memory_order_acquire)) {
            if (stopping_.load(std::memory_order_acquire)) return;
            wake_[stage]->wait();
            continue;
        }
        Job& job = jobs_[next % kJobs];
        const Notification& n = job.notification[stage];
        if (stage == kFragment && job.shared_fragment) {
            // waiting for the very value could miss it: looked at in steps (shared_poll_us)
            while (static_cast<int32_t>(*n.address - n.value) < 0) {
                const uint64_t now = calls::now_us();
                const uint64_t waited = now > job.submit_us ? now - job.submit_us : 0;
                std::this_thread::sleep_for(std::chrono::microseconds(shared_poll_us(waited, shared_took_us_)));
            }
        } else {
            note_result("sceGxmNotificationWait", calls::notification_wait(&n));
        }
        job.done_us[stage] = calls::now_us();
        if (stage == kFragment && job.shared_fragment)
            shared_took_us_ = job.done_us[stage] > job.submit_us ? job.done_us[stage] - job.submit_us : 0;
        waited_[stage].store(next + 1, std::memory_order_release);
    }
}

void SceneTimes::stop() {
    stopping_.store(true, std::memory_order_release);
    for (WakeSignal* wake : wake_) wake->post();
}

// Adds the jobs both waiters have finished, in order, to their places' sums.
void SceneTimes::collect() {
    const uint32_t finished = std::min(waited_[kVertex].load(std::memory_order_acquire) - reported_,
                                       waited_[kFragment].load(std::memory_order_acquire) - reported_);
    for (uint32_t i = 0; i < finished; ++i, ++reported_) {
        const Job& job = jobs_[reported_ % kJobs];
        Sum& sum = sums_[job.place];
        ++sum.scenes;
        // A frame's first scene completes the frame before it.
        if (job.place == 0) {
            if (mean_begun_ && ++mean_frames_ == kMeanFrames) {
                if (vertex_job_ != nullptr)
                    vertex_job_->store(static_cast<uint32_t>(mean_us_ / kMeanFrames), std::memory_order_relaxed);
                mean_us_ = 0;
                mean_frames_ = 0;
            }
            mean_begun_ = true;
        }
        for (int stage = 0; stage < kStages; ++stage) {
            const uint64_t from = std::max(job.submit_us, previous_us_[stage]);
            const uint64_t took = job.done_us[stage] > from ? job.done_us[stage] - from : 0;
            sum.gpu_us[stage] += took;
            if (stage == kVertex) mean_us_ += took;
            sum.latency_us[stage] += job.done_us[stage] - job.submit_us;
            previous_us_[stage] = job.done_us[stage];
        }
        sum.draws += job.info.draws;
        sum.vertices += job.info.vertices;
        sum.indices += job.info.indices;
        sum.last = job.info;
    }
}

void SceneTimes::report(void (*log)(void* context, const char* line), void* context) {
    collect();
    for (uint32_t place = 0; place < kPlaces; ++place) {
        const Sum sum = sums_[place];
        sums_[place] = Sum{};
        if (sum.scenes == 0 || log == nullptr) continue;
        const SceneInfo& i = sum.last;
        const auto each = [&sum](uint64_t total) { return static_cast<double>(total) / sum.scenes; };
        char colour[16] = "none";
        if (i.display) std::snprintf(colour, sizeof colour, "display");
        else if (i.colour) std::snprintf(colour, sizeof colour, "format %u", i.colour_format);
        char line[320];
        std::snprintf(line, sizeof line,
                      "gxm scene %u (x%u): %ux%u colour %s, depth %s load %d store %d, msaa %s, clear quads %d/%d; "
                      "a scene: %.0f draws, %.0f vertices, %.0f indices; GPU ms vertex %.2f fragment %.2f, done after "
                      "end %.2f / %.2f",
                      place, sum.scenes, i.width, i.height, colour, i.depth ? "D24S8" : "spare", i.depth_load,
                      i.depth_store, i.multisampled ? "2x" : "none", i.colour_clear, i.depth_clear, each(sum.draws),
                      each(sum.vertices), each(sum.indices), each(sum.gpu_us[kVertex]) / 1000,
                      each(sum.gpu_us[kFragment]) / 1000, each(sum.latency_us[kVertex]) / 1000,
                      each(sum.latency_us[kFragment]) / 1000);
        log(context, line);
    }
    if (untimed_ != 0 && log != nullptr) {
        char line[80];
        std::snprintf(line, sizeof line, "gxm scene: %u scenes not timed", untimed_);
        log(context, line);
        untimed_ = 0;
    }
}

}  // namespace jet2::gxm
