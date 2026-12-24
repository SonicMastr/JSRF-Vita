// MUSASHI/DeviceSetup.cpp: the assembly against jet2/port/engine/DeviceSetup.cpp.
#include "asm_diff.h"

#include "MUSASHI/GraphicsInitialize.hpp"
#include "MUSASHI/MGameGL.hpp"

namespace engine_under_test {
void __fastcall unpack3Scaled(D3DVECTOR * out, DWORD packed);
}

using namespace asm_diff;

static void compare(DWORD packed, int trial) {
    D3DVECTOR a, b;
    unpack3Scaled(&a, packed);
    engine_under_test::unpack3Scaled(&b, packed);
    expect_same("unpack3Scaled", &a, &b, 12, trial);
}

int main() {
    for (int alpha = 0; alpha < 256; alpha++) {
        compare((DWORD)alpha << 24, alpha);
        compare(((DWORD)alpha << 24) | 0x00FFFFFF, alpha);
        compare(((DWORD)alpha << 24) | (next_bits() & 0x00FFFFFF), alpha);
    }
    for (int trial = 0; trial < 20000; trial++) compare(next_bits(), trial);
    return finish("DeviceSetup");
}
