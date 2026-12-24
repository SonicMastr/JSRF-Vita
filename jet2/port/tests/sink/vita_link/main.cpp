// Not a program to run: run.sh links it with every Vita object of jet2/port/gxm, so that a libgxm call, a kernel
// function or a piece of the renderer that exists only as a declaration fails the check instead of the port's build.
// It makes and destroys the whole renderer, both halves. HostLog is the port's (Jet2 host/host.h), and so are where the
// render thread goes (platform/src/placement.cpp), what counts its cycles (profile/cpu_counters_vita.cpp), who reads the
// cores' load (profile/core_load_vita.cpp) and the heap its staging blocks come from (platform/src/host_memory.cpp).
#include <jet2_platform.h>

#include <stdlib.h>

#include "../../../profile/core_load.h"
#include "../../../profile/cpu_counters.h"
#include "gpu_gxm.h"
#include "host.h"

void HostLog(const char*, ...) {}
void jet2_cpu_counters_frame(int) {}
namespace jet2::profile {
void core_load_thread(int, const char*) {}
}  // namespace jet2::profile

namespace jet2 {
bool cpu3_usable() { return false; }
Placement placement_for(Role, bool) { return {"render", 0, 96, 0, true}; }
void* alloc_unset(size_t bytes) { return malloc(bytes); }
void free_unset(void* block) { free(block); }
}  // namespace jet2

int main() {
    gpu::Device* device = gpu::CreateGxmDevice(nullptr, 960, 544);
    delete device;
    return 0;
}
