// A translated instruction: the handler that runs it, its decoded operands, and for a DO loop the native kernel that
// can run its body, if there is one.
#pragma once
#include <stdint.h>

#include "gp_alu.h"
#include "gp_decode.h"

namespace jet2audio {

class GpEngine;
struct Kernel;
struct Op;
using Handler = void (*)(GpEngine &, const Op &);

struct Op {
	Handler run = nullptr;
	AluFunction alu = nullptr;
	const Kernel * kernel = nullptr;
	Instruction in;
};

// The handler and operands of the instruction at p[at]; a DO also gets its kernel.
Op Translate(const uint32_t * p, uint32_t at);

}  // namespace jet2audio
