// The PC's platform (platform_std.h). Not for the Vita: the port's build compiles every calls/*.cpp, and newlib has no
// pthread_getattr_np.
#ifndef __vita__

#include "platform_std.h"

#include <pthread.h>
#include <stdio.h>

#include <chrono>

namespace jet2::calls {

std::unique_ptr<gxm::WakeSignal> StdPlatform::make_wake_signal(const char*) {
    return std::make_unique<gxm::CvWakeSignal>();
}

bool StdPlatform::start_thread(void (*entry)(void*), void* argument) {
    thread_ = std::thread(entry, argument);
    return true;
}

void StdPlatform::join_thread() {
    if (thread_.joinable()) thread_.join();
}

StackBounds StdPlatform::current_stack() {
    void* low = nullptr;
    size_t bytes = 0;
    pthread_attr_t attributes;
    if (pthread_getattr_np(pthread_self(), &attributes) == 0) {
        pthread_attr_getstack(&attributes, &low, &bytes);
        pthread_attr_destroy(&attributes);
    }
    return {reinterpret_cast<uintptr_t>(low), bytes};
}

uint64_t StdPlatform::now_us() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
                                     std::chrono::steady_clock::now().time_since_epoch())
                                     .count());
}

void StdPlatform::log(const char* line) { fprintf(stderr, "%s\n", line); }

}  // namespace jet2::calls

#endif  // __vita__
