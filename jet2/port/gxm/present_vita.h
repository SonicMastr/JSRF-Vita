// The display queue's callback: shows the buffer of one DisplayEntry (gxm_calls.h). libgxm calls it, on its own thread,
// once the GPU has finished the buffer (Graphics Internals Guide 3.8). It must not wait for the GPU.
#pragma once

namespace jet2::gxm {

void flip_display(const void* entry);

}  // namespace jet2::gxm
