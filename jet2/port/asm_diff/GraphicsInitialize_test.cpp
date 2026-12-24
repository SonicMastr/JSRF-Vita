// MUSASHI/GraphicsInitialize.cpp: the assembly against jet2/port/engine/GraphicsInitialize.cpp.
#include "asm_diff.h"

#include <cfenv>

#include "MUSASHI/GraphicsInitialize.hpp"

namespace engine_under_test {
int ROUND(float value);
}

using namespace asm_diff;

static void compare(float value, int trial) {
    const int a = ROUND(value);
    const int b = engine_under_test::ROUND(value);
    expect_same("ROUND", &a, &b, 4, trial);
}

int main() {
    const float edges[] = {0.0f,          -0.0f,         0.5f,          -0.5f,         1.5f,          -1.5f,
                           2.5f,          -2.5f,         0.49999997f,   8388607.5f,    -8388607.5f,   2147483520.0f,
                           2147483648.0f, -2147483648.0f, -2147483904.0f, 1e30f,       -1e30f,        1e-45f,
                           INFINITY,      -INFINITY,     NAN,           -NAN};
    for (int i = 0; i < (int)(sizeof(edges) / sizeof(edges[0])); i++) compare(edges[i], i);

    for (int trial = 0; trial < 20000; trial++) {
        compare(next_float(1000.0f), trial);
        compare((float)((int)(next_bits() % 2001) - 1000) + 0.5f, trial);   // ties
        const uint32_t bits = next_bits();                                  // any float, NaNs and huge ones too
        float any;
        memcpy(&any, &bits, 4);
        compare(any, trial);
    }
    return finish("GraphicsInitialize");
}
