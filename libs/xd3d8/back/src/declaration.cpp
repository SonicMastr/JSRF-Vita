// D3DVSD declarations. Token layout (XDK 4134; Cxbx XbD3D8Types.h X_D3DVSD_*, and the walk of 0x0018FCF0):
//  * bits 29-31 are the token type: 0 NOP, 1 STREAM, 2 STREAMDATA, 3 TESSELLATOR, 4 CONSTMEM, 5 EXT, 7 END (all ones);
//  * STREAM: the stream number in bits 0-3; bit 28 marks a tessellator stream;
//  * STREAMDATA: a register (data type in bits 16-23, register in bits 0-4), or with bit 28 set a skip of bits 16-19
//    dwords, or bytes when bit 27 is set too (D3DVSD_SKIPBYTES). Offsets accumulate in token order.
#include "xd3d8_back/declaration.h"

#include <cstring>

namespace xd3d8::detail {
namespace {

constexpr DWORD kTokenTypeShift = 29;
constexpr DWORD kTokenNop = 0, kTokenStream = 1, kTokenStreamData = 2;
constexpr DWORD kEnd = 0xFFFFFFFF;
constexpr DWORD kSkipFlag = 0x10000000;        // STREAMDATA: a skip; STREAM: a tessellator stream
constexpr DWORD kSkipBytesFlag = 0x08000000;   // with kSkipFlag: the count is bytes, not dwords
constexpr DWORD kStreamNumberMask = 0xF;
constexpr DWORD kRegisterMask = 0x1F;
constexpr DWORD kInputRegisters = 16;          // v0-v15
// D3DVSDT data types (facts §3; Cxbx X_D3DVSDT_*). For FLOATn the float count is the high nibble.
constexpr DWORD kFloat1 = 0x12, kFloat2 = 0x22, kFloat3 = 0x32, kFloat4 = 0x42, kPByte4 = 0x44;

uint16_t type_size(DWORD type) {
    switch (type) {
    case kFloat1: return 4;
    case kFloat2: return 8;
    case kFloat3: return 12;
    case kFloat4: return 16;
    case kPByte4: return 4;
    default: return 0;   // not readable by xd3d8
    }
}

}  // namespace

bool parse_declaration(const std::vector<DWORD>& tokens, ShaderInputs& inputs, DWORD& bad_token) {
    inputs = ShaderInputs{};
    uint32_t offset = 0;
    for (const DWORD token : tokens) {
        if (token == kEnd) break;
        const DWORD type = token >> kTokenTypeShift;
        if (type == kTokenNop && token == 0) continue;
        if (type == kTokenStream && (token & kStreamNumberMask) == 0 && (token & kSkipFlag) == 0) continue;
        if (type == kTokenStreamData && (token & kSkipFlag) != 0) {
            const DWORD count = (token >> 16) & 0xF;
            offset += (token & kSkipBytesFlag) != 0 ? count : count * 4;
            continue;
        }
        if (type == kTokenStreamData) {
            const DWORD reg = token & kRegisterMask;
            const uint16_t size = type_size((token >> 16) & 0xFF);
            if (size != 0 && reg < kInputRegisters && inputs.count < kInputRegisters) {
                inputs.registers[inputs.count++] = {uint8_t(reg), uint8_t((token >> 16) & 0xFF), uint16_t(offset)};
                offset += size;
                continue;
            }
        }
        bad_token = token;   // anything else: another stream, tessellator, constants, extensions, an unread type
        return false;
    }
    inputs.size = uint16_t(offset);
    return true;
}

void fetch_inputs(const ShaderInputs& inputs, const uint8_t* vertex, xshader::VertexIn& in) {
    for (uint8_t i = 0; i < inputs.count; ++i) {
        const InputRegister& r = inputs.registers[i];
        const uint8_t* src = vertex + r.offset;
        float* dst = in.v[r.reg];
        if (r.type == kPByte4) {
            for (int k = 0; k < 4; ++k) dst[k] = float(src[k]) / 255.0f;
            continue;
        }
        dst[0] = 0.0f;
        dst[1] = 0.0f;
        dst[2] = 0.0f;
        dst[3] = 1.0f;
        std::memcpy(dst, src, size_t(r.type >> 4) * sizeof(float));   // FLOATn: n floats over the (0, 0, 0, 1) pad
    }
}

}  // namespace xd3d8::detail
