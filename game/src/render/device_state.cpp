// Small state wrappers of the render library (render.h): the texture table, a sampler's address modes, the transform
// getter and the shader record setters. Disassembly 0x0014D9F0-0x0014DA2A, 0x0014FDE0-0x0014FE21,
// 0x00150170-0x001501E0 and 0x001542A0-0x00154355.
#include "game/global.h"
#include "game/guest.h"
#include "game/recomp/cpu.h"
#include "render/render.h"

namespace game::render {

namespace {

constexpr xmem::GuestAddr kSetTexture = 0x0018DF10;     // D3DDevice_SetTexture(stage, texture)
constexpr xmem::GuestAddr kGetTransform = 0x0018CD70;   // D3DDevice_GetTransform(type, out)

// A store into D3D's shadow region, which the D3D front's own core must hear of in program order, as the translation's
// stores there do (spec M26-D6: game/recomp/cpu.h ShadowAccess).
void store_shadow(xmem::GuestAddr address, uint32_t value) {
    global<uint32_t>(address) = value;
    if (recomp::g_shadow_store_hook) recomp::g_shadow_store_hook(address, 4);
}

}  // namespace

// 0x0014FDE0: MOV EAX,[ESP+0xC]; CMP EAX,[0x00264F70]; JGE error. -1 sets no texture (PUSH 0); any other index reads the
// table at [0x00264F68] (PUSH [table + index * 4]).
uint32_t set_texture_by_index(xmem::GuestAddr /*self*/, uint32_t stage, int32_t index) {
    if (index >= global<int32_t>(kTextureTableCount)) return kInvalidArgument;
    uint32_t texture = 0;
    if (index != -1) {
        const xmem::GuestAddr table = global<xmem::GuestAddr>(kTextureTable);
        texture = global<uint32_t>(table + uint32_t(index) * 4u);
    }
    guest::call_stdcall(kSetTexture, {stage, texture});
    return 0;
}

// 0x00150170: the mode with bits 8-10 cleared (the OR 0x700 before the AND at 0x00150179 is overwritten by it). The
// shadow of sampler `stage` is 0x80 bytes at 0x0019DEE0 + (stage << 7); the dirty mask at 0x0019DED8 takes bit
// (stage & 31) (SHL ESI,CL masks the count).
uint32_t set_stage_addressing(xmem::GuestAddr /*self*/, uint32_t stage, uint32_t mode) {
    uint32_t value;
    switch (mode & 0xFFFFF8FFu) {
        case 0: value = 3; break;
        case 1: value = 1; break;
        case 2: value = 2; break;
        default: return kInvalidArgument;
    }
    const xmem::GuestAddr shadow = kSamplerShadows + (stage << 7);
    const uint32_t dirty = global<uint32_t>(kSamplerDirtyMask);
    store_shadow(shadow, value);
    store_shadow(shadow + 4, value);
    store_shadow(shadow + 8, value);
    store_shadow(kSamplerDirtyMask, dirty | (1u << (stage & 31)));
    return 0;
}

// 0x001542A0: type 1 copies the sixteen dwords at 0x00264EF8 (the view transform 0x00154420 keeps); any other type asks
// D3D. 0x00154343-0x00154355: a non-zero fourth argument transposes `out` (0x00154250 with ECX = out).
uint32_t get_transform(xmem::GuestAddr /*self*/, uint32_t type, xmem::GuestAddr out, uint32_t transpose) {
    if (type != 1) {
        guest::call_stdcall(kGetTransform, {type, out});
    } else {
        // Spec M22-R8: the sixteen dwords are copied and, when `transpose` asks for it, stored transposed at once (what the
        // copy followed by 0x00154250's six swaps leaves). Equal bytes needs the source and the destination apart (the
        // copy loop of 0x001542A0 has no call and no other thread writes between its reads and writes); callers pass
        // the staging area 0x00264C60, the copy is at 0x00264EF8. Overlapping blocks run the original's two steps.
        const uint32_t* shadow = xmem::host<uint32_t>(kTransformShadowCopy);
        uint32_t* destination = xmem::host<uint32_t>(out);
        const uintptr_t s = reinterpret_cast<uintptr_t>(shadow), d = reinterpret_cast<uintptr_t>(destination);
        if (s + sizeof(Matrix4) <= d || d + sizeof(Matrix4) <= s) {
            if (transpose != 0) {
                for (uint32_t r = 0; r < 4; ++r) {
                    destination[0 + r] = shadow[4 * r + 0];
                    destination[4 + r] = shadow[4 * r + 1];
                    destination[8 + r] = shadow[4 * r + 2];
                    destination[12 + r] = shadow[4 * r + 3];
                }
            } else {
                for (uint32_t i = 0; i < 16; ++i) destination[i] = shadow[i];
            }
            return 0;
        }
        for (uint32_t i = 0; i < 16; ++i) global<uint32_t>(out + 4 * i) = global<uint32_t>(kTransformShadowCopy + 4 * i);
    }
    if (transpose != 0) transpose_matrix(xmem::host<Matrix4>(out));
    return 0;
}

// 0x0014D9F0: the record's +0xC goes to the context's +0x68, its +4 to both 0x00264C18 and 0x00264C1C (read three
// times), then SetVertexShader(+4).
uint32_t set_shader_record(xmem::GuestAddr record) {
    const xmem::GuestAddr context = global<xmem::GuestAddr>(kRenderContextPointer);
    global<uint32_t>(context + 0x68) = global<uint32_t>(record + 0xC);
    global<uint32_t>(kSetVertexShaderRecordSlot) = global<uint32_t>(record + 4);
    global<uint32_t>(kCurrentVertexShader) = global<uint32_t>(record + 4);
    guest::call_stdcall(xdk::kSetVertexShader, {global<uint32_t>(record + 4)});
    return 0;
}

void clear_shader_block(xmem::GuestAddr /*unused*/) {
    global<uint32_t>(kSetVertexShaderRecordSlot) = 0;
}

}  // namespace game::render
