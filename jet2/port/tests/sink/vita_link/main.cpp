// Not a program to run: run.sh links it with every Vita object of jet2/port/gxm, so that a libgxm call or a kernel
// function that exists only as a declaration fails the check instead of the port's build.
#include "render_thread_vita.h"

int main() {
    using namespace jet2::gxm;
    VitaContext context;
    std::string err;
    if (!context.create(ContextSizes{}, nullptr, nullptr, err)) return 1;
    RenderThreadArgs args;
    args.context = &context;
    RenderThread thread;
    if (!thread.start(args, err)) return 2;
    thread.join();
    context.destroy();
    return 0;
}
