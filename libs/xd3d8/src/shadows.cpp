#include "shadows.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace xd3d8::detail {

uint8_t* Shadows::checked(DWORD address) const {
    if (!base_ || !in_region(address)) {
        std::fprintf(stderr, "xd3d8: shadow access at 0x%08X is outside 0x%08X-0x%08X or not attached\n", address,
                     kD3DGlobalsBase, kD3DGlobalsEnd);
        std::abort();
    }
    return base_ + (address - kD3DGlobalsBase);
}

DWORD Shadows::read(DWORD address) const {
    DWORD v;
    std::memcpy(&v, checked(address), 4);
    return v;
}

void Shadows::write(DWORD address, DWORD value) {
    std::memcpy(checked(address), &value, 4);
}

Shadows& shadows() {
    static Shadows s;
    return s;
}

}  // namespace xd3d8::detail
