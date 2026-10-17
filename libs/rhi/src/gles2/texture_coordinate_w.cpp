#include "gles2/direct_reads.h"

#include <xshader/xshader.h>

// unwritten_texture_w lives apart from direct_reads.cpp so the GXM key derivation (rhi_gxm, which does not link the
// GLES2 backend) can use it: the unit_q bit is derived from the same function on both renderers.
namespace rhi::gles2 {

uint8_t unwritten_texture_w(const xshader::Program& program) {
    uint8_t written = 0;
    for (const xshader::Instruction& ins : program.code) {
        // Output masks use the NV2A bit order, x = 8 ... w = 1 (xshader.h).
        if (ins.output < xshader::Output::T0 || ins.output > xshader::Output::T3 || (ins.output_mask & 1) == 0)
            continue;
        written = uint8_t(written | (1u << (unsigned(ins.output) - unsigned(xshader::Output::T0))));
    }
    return uint8_t(~written & 15u);
}

}  // namespace rhi::gles2
