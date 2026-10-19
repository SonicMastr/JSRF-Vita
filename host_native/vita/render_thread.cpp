#include "vita/render_thread.h"

#include <xplat/xplat.h>

#include <cstdio>

#include "boot.h"
#include "thread_layout.h"
#include "vita/budget.h"

namespace host::native_host {
namespace {

struct RenderStart {
    const Options* options;
};

int render_main(void* arg) {
    const RenderStart& start = *static_cast<const RenderStart*>(arg);
    return boot(*start.options);
}

}  // namespace

int run_on_render_thread(const Options& options) {
    RenderStart start{&options};
    xplat_thread* thread = xplat_thread_create_placed(&render_main, &start, vita::kMainStackBytes, "render",
                                                      render_start_placement(options.thread_layout, options.game_cpu));
    if (!thread) {
        // Before boot's logger: main exits with this result, as it does for a bad configuration.
        std::fprintf(stderr, "jsrf-native: cannot create the render thread (spec M18-D5)\n");
        return 1;
    }
    return xplat_thread_join(thread);
}

}  // namespace host::native_host
