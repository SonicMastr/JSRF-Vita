#include "shadows.h"

#include <cstdio>
#include <cstdlib>

namespace xd3d8::detail {

Shadows g_shadows;

void Shadows::fail(DWORD address) {
    std::fprintf(stderr, "xd3d8: shadow access at 0x%08X is outside 0x%08X-0x%08X or not attached\n", address,
                 kD3DGlobalsBase, kD3DGlobalsEnd);
    std::abort();
}

}  // namespace xd3d8::detail
