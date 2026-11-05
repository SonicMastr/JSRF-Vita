#include "shadows.h"

#include <cstdio>
#include <cstdlib>

namespace xd3d8::detail {

Shadows g_shadows;
Shadows g_front_shadows;
Shadows* g_game_thread_view = &g_shadows;
uintptr_t g_front_log_stack_low = 0;
uintptr_t g_front_log_stack_high = 0;

void Shadows::fail(DWORD address) {
    std::fprintf(stderr, "xd3d8: shadow access at 0x%08X is outside 0x%08X-0x%08X or not attached\n", address,
                 kD3DGlobalsBase, kD3DGlobalsEnd);
    std::abort();
}

}  // namespace xd3d8::detail
