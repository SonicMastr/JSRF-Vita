// The PC's platform (platform_std.h). Not for the Vita: the port's build compiles every calls/*.cpp, and newlib has no
// pthread_getattr_np.
#ifndef __vita__

#include "platform_std.h"

#include <pthread.h>
#include <stdio.h>

namespace jet2::calls {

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

void StdPlatform::log(const char* line) { fprintf(stderr, "%s\n", line); }

}  // namespace jet2::calls

#endif  // __vita__
