// Not a program to run: run.sh links it with every Vita object of jet2/port/gxm, so that a libgxm call, a kernel
// function or a piece of the renderer that exists only as a declaration fails the check instead of the port's build.
// It makes and destroys the whole renderer, both halves. HostLog is the port's (Jet2 host/host.h).
#include "gpu_gxm.h"
#include "host.h"

void HostLog(const char*, ...) {}

int main() {
    gpu::Device* device = gpu::CreateGxmDevice(nullptr, 960, 544);
    delete device;
    return 0;
}
