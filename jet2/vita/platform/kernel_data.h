// The kernel's variables that the decompiled XAPI names (spec M28-D7).
#pragma once

namespace xkrnl {
class Kernel;
}

// Points each variable at the kernel's storage for it. Call once, after the kernel is created and before any game
// code runs; the pointers stay valid for the kernel's life.
void jet2_bind_kernel_data(xkrnl::Kernel &kernel);
