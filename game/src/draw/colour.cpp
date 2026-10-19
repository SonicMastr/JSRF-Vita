// The colour packers 0x001560C0 and 0x00156050 and the material table's colour read 0x00150D90 (draw.h; plan M18
// T6.3).
#include <cstring>

#include "draw/draw.h"
#include "game/global.h"
#include "math/math.h"

namespace game::draw {

namespace {

// FLD dword; FMUL dword 255.0 (0x001C4CCC); FSTP dword; then round_float (0x0014C690, CVTSS2SI): the product at the
// x87's 53 bits (exact: 24 bits times 8), stored as a float, then rounded to an integer under the MXCSR's rounding
// (to nearest, ties to even). Its whole EAX is used.
uint32_t channel(float value) {
    return uint32_t(math::round_float(float(double(value) * 255.0)));
}

}  // namespace

// 0x001560C0: ESI = r, EBX = g, EAX = b (in that order of calls); SHL ESI,8; OR ESI,EBX; SHL ESI,8; OR EAX,ESI.
uint32_t pack_rgb(const ColourValue* colour) {
    const uint32_t r = channel(colour->r);
    const uint32_t g = channel(colour->g);
    const uint32_t b = channel(colour->b);
    return (((r << 8) | g) << 8) | b;
}

// 0x00156050: EDI = r, EBX = g, EBP = b, EAX = a; SHL EAX,8; OR EAX,EDI; SHL EAX,8; OR EAX,EBX; SHL EAX,8; OR EAX,EBP.
uint32_t pack_argb(const ColourValue* colour) {
    const uint32_t r = channel(colour->r);
    const uint32_t g = channel(colour->g);
    const uint32_t b = channel(colour->b);
    const uint32_t a = channel(colour->a);
    return (((((a << 8) | r) << 8) | g) << 8) | b;
}

// 0x00150D90. ESI = *(0x00264D4C) + index * 0x50. The selector's branches (CMP EAX,8; JA; JE; DEC; DEC; SUB 2, then
// CMP with 0x10, 0x20 and 0x100): each packs from the record into `out`, or copies, and returns 0 (XOR EAX,EAX); any
// other selector returns E_INVALIDARG (0x00150E24). The packers' ECX (`self` + 4) is never read by them.
uint32_t get_material_colour(xmem::GuestAddr /*self*/, uint32_t index, uint32_t selector, uint32_t* out) {
    const MaterialRecord* record =
        xmem::host<MaterialRecord>(global<xmem::GuestAddr>(kMaterialTablePointer) + index * uint32_t(sizeof(MaterialRecord)));
    switch (selector) {
    case 1:
        *out = pack_argb(&record->diffuse);
        return 0;
    case 2:
        *out = pack_rgb(&record->specular);
        return 0;
    case 4:
        *out = pack_rgb(&record->ambient);
        return 0;
    case 8:
        *out = pack_rgb(&record->emissive);
        return 0;
    case 0x10:
        std::memcpy(out, &record->power, 4);   // MOV ECX,[ESI+0x40]; MOV [EDX],ECX
        return 0;
    case 0x20: {
        // 0x00150E40: the stores in the original's order: diffuse, specular, ambient, emissive, then the power.
        out[0] = pack_argb(&record->diffuse);
        out[1] = pack_rgb(&record->specular);
        out[2] = pack_rgb(&record->ambient);
        out[3] = pack_rgb(&record->emissive);
        std::memcpy(&out[4], &record->power, 4);
        return 0;
    }
    case 0x100:
        // 0x00150E2E: MOV ECX,0x11; REP MOVSD: D3DMATERIAL8's 0x44 bytes, dword by dword upward.
        for (uint32_t i = 0; i < 0x11; ++i) std::memcpy(&out[i], reinterpret_cast<const uint8_t*>(record) + 4 * i, 4);
        return 0;
    default:
        return kInvalidArgument;
    }
}

}  // namespace game::draw
