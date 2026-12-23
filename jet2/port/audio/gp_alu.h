// The data ALU operation of a parallel instruction, which its low byte names (the Family Manual's tables A-12 and
// A-14): one function for each of the 256 values.
#pragma once
#include <stdint.h>

namespace jet2audio {

class GpEngine;
using AluFunction = void (*)(GpEngine &);

// The operation of the byte, or nullptr for a byte that names none.
AluFunction AluFor(uint8_t byte);

}  // namespace jet2audio
