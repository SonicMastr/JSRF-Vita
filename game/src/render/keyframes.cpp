// The keyframe cursor functions of the render library (render.h): 0x0015F3D0, 0x0015F3F0 and their two owner-taking
// wrappers 0x0015F4A0 and 0x0015F4C0. Disassembly 0x0015F3D0-0x0015F4D5.
#include <cstring>

#include "game/float4.h"
#include "game/global.h"
#include "render/render.h"

namespace game::render {

namespace {

KeyframeCursor* cursor_of(xmem::GuestAddr owner) {
    return xmem::host<KeyframeCursor>(global<xmem::GuestAddr>(owner + 0x44));
}

}  // namespace

void select_keyframe(KeyframeCursor* cursor, int32_t index) {
    // 0x0015F3D0-0x0015F3D5: CMP EAX,EDX; JLE skip (signed).
    if (cursor->count <= index) return;
    // 0x0015F3D8-0x0015F3E8: IMUL EDX,EAX; ADD EBX,EDX; ADD EAX,EBX, all 32-bit.
    const uint32_t current = cursor->base + uint32_t(index) * cursor->stride;
    cursor->current = current;
    cursor->next = current + cursor->stride;
}

void select_keyframe_of(xmem::GuestAddr owner, int32_t index) {
    select_keyframe(cursor_of(owner), index);
}

void blend_keyframes(const KeyframeCursor* cursor, float* out, float t) {
    uint32_t bits;
    std::memcpy(&bits, &t, sizeof bits);
    // 0x0015F3F4-0x0015F3FE: CMP EAX,0 and CMP EAX,0x3F800000 compare the argument's bits, so -0.0f is not "zero".
    const float* current = xmem::host<float>(cursor->current);
    if (bits == 0) {
        Float4::load(current).store(out);
        return;
    }
    const float* next = xmem::host<float>(cursor->next);
    if (bits == 0x3F800000u) {
        Float4::load(next).store(out);
        return;
    }
    // 0x0015F409-0x0015F41F: current + (next - current) * t, SUBPS, MULPS, ADDPS with t in every lane.
    const float lanes[4] = {t, t, t, t};
    const Float4 a = Float4::load(current);
    const Float4 b = Float4::load(next);
    (a + (b - a) * Float4::load(lanes)).store(out);
}

void blend_keyframes_of(xmem::GuestAddr owner, float* out, float t) {
    blend_keyframes(cursor_of(owner), out, t);
}

}  // namespace game::render
