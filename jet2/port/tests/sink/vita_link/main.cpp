// Not a program to run: run.sh links it with every Vita object of jet2/port/gxm, so that a libgxm call, a kernel
// function or a piece of the renderer that exists only as a declaration fails the check instead of the port's build.
// It starts the render platform as the device does. HostLog is the port's (Jet2 host/host.h).
#include <cstdlib>

#include "host.h"
#include "render_platform.h"

void HostLog(const char*, ...) {}

namespace {

class MallocStaging final : public jet2::gxm::Staging {
public:
    void* allocate(uint32_t bytes) override { return std::malloc(bytes); }
    void release(void* block) override { std::free(block); }
};

}  // namespace

int main() {
    using namespace jet2::gxm;
    auto platform = create_vita_render_platform(nullptr, 960, 544);
    if (!platform) return 1;
    auto records = platform->make_wake_signal("records");
    auto room = platform->make_wake_signal("room");
    auto done = platform->make_wake_signal("gpu");
    if (!records || !room || !done) return 2;
    static uint32_t ring_memory[1024];
    Ring ring(ring_memory, sizeof ring_memory, *records, *room);
    GpuProgress progress(*done);
    MallocStaging staging;
    InlineResourceWorker worker;
    Bank bank;
    const RenderThreadSetup setup{ring, progress, staging, worker, bank, platform->memory(), 960, 544};
    if (!platform->start(setup)) return 3;
    platform->join();
    return 0;
}
