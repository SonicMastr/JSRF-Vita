#pragma once
// Vertex-shader declarations (spec M3b §4.5 "Inputs"): which bytes of a stream-0 vertex feed which input register
// v0-v15, and how they expand to four floats.
#include <xshader/xshader.h>

#include <cstdint>
#include <vector>

#include "xd3d8_back/d3d_layouts.h"

namespace xd3d8::detail {

struct InputRegister {
    uint8_t reg = 0;       // v0-v15
    uint8_t type = 0;      // D3DVSDT: 0x12, 0x22, 0x32, 0x42 = FLOAT1-4, 0x44 = PBYTE4 (facts §3)
    uint16_t offset = 0;   // bytes from the start of the vertex
};

struct ShaderInputs {
    InputRegister registers[16];
    uint8_t count = 0;
    uint16_t size = 0;     // bytes the declaration spans; a stream stride shorter than this cannot feed it
};

// Reads a D3DVSD token list (up to D3DVSD_END). False, with `bad_token` set to the first token xd3d8 cannot read: a
// stream other than 0 or a tessellator stream, a tessellator, constant or extension token, a register past v15, or a
// data type other than FLOAT1-4 and PBYTE4 (the only ones the game's 154 declarations use; facts §3).
bool parse_declaration(const std::vector<DWORD>& tokens, ShaderInputs& inputs, DWORD& bad_token);

// Fills the declared registers of `in` from one vertex's bytes: FLOATn padded with (0, 0, 1) to (x, 0, 0, 1),
// (x, y, 0, 1), (x, y, z, 1); PBYTE4 as the four bytes / 255 in memory order (facts §4). Other registers are left as
// they are.
void fetch_inputs(const ShaderInputs& inputs, const uint8_t* vertex, xshader::VertexIn& in);

}  // namespace xd3d8::detail
