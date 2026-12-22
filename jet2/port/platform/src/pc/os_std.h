// Knobs of the PC implementation of the OS interface, for the tests.
#pragma once

#include <stddef.h>

namespace jet2::os {

// The memory block_alloc may give out in all; 0: the Vita's usual user budget (300 MB).
void set_memory_budget(size_t bytes);

}  // namespace jet2::os
