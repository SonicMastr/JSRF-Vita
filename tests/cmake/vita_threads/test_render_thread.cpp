// Spec M18-D5, "The render thread" (host_native/vita/render_thread.cpp): on the Vita main runs the whole boot on a thread
// it creates with the layout's render placement, at 160 with the main thread's 512 KiB stack: under m18 on the other of
// CPU0 and CPU1 from the game's, under default on every CPU (the main thread's placement before M18). Here
// xplat_thread_create_placed records what it was given and runs the thread on a std::thread; boot records where it ran.
#include <xkrnl/thread_layout.h>
#include <xplat/xplat.h>

#include <cstdio>
#include <thread>

#include "boot.h"
#include "vita/render_thread.h"

namespace {

struct Created {
    bool called = false;
    size_t stack = 0;
    xplat_placement placement{};
    char name[32] = {};
};
Created g_created;
std::thread::id g_boot_thread;
int g_boot_result = 0;

}  // namespace

struct xplat_thread {
    std::thread host;
    int result = 0;
};

extern "C" xplat_thread* xplat_thread_create_placed(xplat_thread_fn fn, void* arg, size_t stack_size, const char* name,
                                                    xplat_placement placement) {
    g_created.called = true;
    g_created.stack = stack_size;
    g_created.placement = placement;
    std::snprintf(g_created.name, sizeof g_created.name, "%s", name);
    auto* t = new xplat_thread;
    t->host = std::thread([t, fn, arg] { t->result = fn(arg); });
    return t;
}

extern "C" int xplat_thread_join(xplat_thread* thread) {
    thread->host.join();
    const int result = thread->result;
    delete thread;
    return result;
}

namespace xkrnl {
// host_common/thread_layout.cpp's install_thread_layout gives xkrnl its policy; not called here.
void set_placement_policy(PlacementPolicy, uint32_t) {}
}  // namespace xkrnl

namespace host::native_host {
int boot(const Options&) {
    g_boot_thread = std::this_thread::get_id();
    return g_boot_result;
}
}  // namespace host::native_host

int main() {
    // --thread-layout m18 --game-cpu 0: the render thread on CPU1, at 160 until it raises itself.
    host::Options m18;
    m18.thread_layout = host::ThreadLayout::M18;
    m18.game_cpu = 0;
    g_boot_result = 7;
    if (host::native_host::run_on_render_thread(m18) != 7) return 1;
    if (!g_created.called || g_created.stack != (512u << 10)) return 2;
    if (g_created.placement.vita_priority != 160 || g_created.placement.vita_cpu_mask != 0x20000) return 3;
    if (g_boot_thread == std::this_thread::get_id()) return 4;   // boot ran on the created thread, not on main's
    // --game-cpu 1: CPU0.
    m18.game_cpu = 1;
    if (host::native_host::run_on_render_thread(m18) != 7 || g_created.placement.vita_cpu_mask != 0x10000) return 5;
    // --thread-layout default: 160 on every CPU, the main thread's placement before M18.
    host::Options plain;
    g_boot_result = 0;
    if (host::native_host::run_on_render_thread(plain) != 0) return 6;
    if (g_created.placement.vita_priority != 160 || g_created.placement.vita_cpu_mask != 0) return 7;
    std::puts("vita_render_thread: ok");
    return 0;
}
