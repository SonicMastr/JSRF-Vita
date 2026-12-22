// The game's start. The XBE's entry, XAPI's mainCRTStartup (XDK/Xapi/xapi0.c), sizes the thread-local block from the
// PE TLS directory and starts mainXapiStartup on a new thread; here the kernel's entry thread calls it directly.
//
// scripts/jet2_vita_link.sh renames, in the game's objects: `main` to jet2_game_main (this program has its own main),
// xapi0.c's calls of _cinit and _rtinit to jet2_cinit and jet2_rtinit, and the game's .init_array sections to
// jet2_ctors. The last keeps the Xbox's order: the game's C++ constructors run after XapiInitProcess, on the game's
// thread, not before main. Some of them call the kernel (data_001CC118.cpp's calls XGetVideoFlags), which does not
// exist before main.
#include <cstdint>

#include <xmem/guest.h>

#include "host.h"

extern "C" {
uint32_t mainXapiStartup(void* parameter);   // XDK/Xapi/xapi0.c

// The bytes of thread-local block CreateThread asks the kernel for (thread.c); storage in platform/xapi_commons.cpp.
extern uint32_t XapiTlsSize;

// The game's constructors, in link order; the linker defines the two bounds of a section with a C identifier's name.
extern void (*__start_jet2_ctors[])(void) __attribute__((weak));
extern void (*__stop_jet2_ctors[])(void) __attribute__((weak));

// In place of xapi0dat.c's drivers, which walk from one array of the Microsoft linker's .CRT$ sections to another;
// every array there is empty, and GNU ld does not promise their order.
void jet2_rtinit(void) {}

void jet2_cinit(void) {
    for (void (**constructor)(void) = __start_jet2_ctors; constructor < __stop_jet2_ctors; ++constructor)
        (*constructor)();
}
}

namespace jet2::host {
namespace {

// What mainCRTStartup computes from XAPI's TLS directory (xapitls.c: no data, 0xC bytes of zero fill): AGENTS.md
// "TLS area". The XAPI units' __declspec(thread) variables are thread-locals of this program, so the Xbox block only
// has to exist for XapiThreadStartup to fill and for XapiIsXapiThread to find.
constexpr uint32_t kXapiTlsSize = 0x14;

// The game thread's placement under the thread layout (spec M18-D5), applied by the thread itself: the game's main
// loop runs on the kernel's entry thread here, where the XBE's entry made a second thread for it.
xplat_placement g_game_placement{};
bool g_place_game_thread = false;

uint32_t start_game() {
    if (g_place_game_thread) xplat_thread_set_own_placement(g_game_placement);
    XapiTlsSize = kXapiTlsSize;
    return mainXapiStartup(nullptr);   // returns only through XapiBootToDash, which ends the guest
}

}  // namespace

void place_game_thread(const xplat_placement& placement) {
    g_game_placement = placement;
    g_place_game_thread = true;
}

xkrnl::EntryPoint game_entry_point() {
    return xmem::guest(reinterpret_cast<const void*>(&start_game));
}

}  // namespace jet2::host
