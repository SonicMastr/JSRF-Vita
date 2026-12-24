// Not a program to run: run.sh links it with every Vita object of jet2/port/gxm, so that a libgxm call, a kernel
// function or a piece of the renderer that exists only as a declaration fails the check instead of the port's build.
// It makes and destroys the whole renderer, both halves. HostLog is the port's (Jet2 host/host.h), and so is where the
// render thread goes (platform/src/placement.cpp) and what counts its cycles (profile/cpu_counters_vita.cpp).
#include <jet2_platform.h>

#include "../../../profile/cpu_counters.h"
#include "gpu_gxm.h"
#include "host.h"

void HostLog(const char*, ...) {}
void jet2_cpu_counters_frame(int) {}

namespace jet2 {
bool cpu3_usable() { return false; }
Placement placement_for(Role, bool) { return {"render", 0, 96, 0, true}; }
}  // namespace jet2

int main() {
    gpu::Device* device = gpu::CreateGxmDevice(nullptr, 960, 544);
    delete device;
    return 0;
}
