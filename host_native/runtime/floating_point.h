#pragma once
#include <cstdint>

namespace native {
inline void prepare_float_environment() {
#if defined(__arm__) && defined(__VFP_FP__)
    // Cortex-A9 FPU TRM, FPSCR register: DN/FZ are bits 25/24 and RMode is 23:22.
    // Vita main and SDL threads start at 0x03000000, flushing guest denormals.
    // The guest starts with MXCSR 0x1F80 and round-to-nearest; retain status flags.
    uint32_t control;
    asm volatile("vmrs %0, fpscr" : "=r"(control));
    control &= ~uint32_t(0x03C00000);
    asm volatile("vmsr fpscr, %0" : : "r"(control) : "memory");
#endif
}
}  // namespace native
