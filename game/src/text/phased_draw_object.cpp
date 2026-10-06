// The drawing object with a random phase (game/src/text/text.h): its constructor 0x0003D790, which builds on the
// drawing object's (game/src/draw/) and steps the seeded generator at 0x00251F28 (game/src/random/).
#include "draw/draw.h"
#include "game/global.h"
#include "random/random.h"
#include "text/text.h"

namespace game::text {

// 0x0003D790. The MSVC exception frame is not decompiled (spec M12-D7): nothing in it throws. After the base's
// constructor (CALL 0x00048100): the flags' bit 9 (OR EAX,0x200), the vtable, then the fields in the original's order
// (+0x74, +0x78, +0x7C, +0x80, +0x88, +0x84, +0x8C, +0x94, each an immediate or a register MOV), the phase (MOV ECX,
// 0x00251F28; CALL 0x00066950; FSTP to +0x98) and +0x9C. +0x90 is not written. MOV EAX,ESI.
PhasedDrawObject* construct_phased_draw_object(PhasedDrawObject* self) {
    draw::construct_draw_object(&self->base);
    self->base.flags |= kPhasedDrawObjectFlag;
    self->base.vtable = kPhasedDrawObjectVtable;
    self->float_0x74 = 0x3F70A3D7;   // 0.94f
    self->float_0x78 = 0x3F19999A;   // 0.6f
    self->float_0x7C = 0x41A00000;   // 20.0f
    self->float_0x80 = 0x3F800000;   // 1.0f
    self->dword_0x88 = 0;
    self->dword_0x84 = 0;
    self->float_0x8C = 0xBF800000;   // -1.0f
    self->float_0x94 = 0x3F800000;   // 1.0f
    self->phase = float(random::next_fraction(&global<random::Generator>(kPhaseGenerator)));
    self->dword_0x9C = 0;
    return self;
}

}  // namespace game::text
