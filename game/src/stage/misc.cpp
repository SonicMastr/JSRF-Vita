// Small functions of the stage file (stage.h): a float table, a setter, two colour packers, and a scene draw.
#include "game/global.h"
#include "game/guest.h"
#include "math/math.h"
#include "stage/stage.h"

namespace game::stage {
namespace {

// A colour channel as the packers make it: clamped to [0, 1] with 0x0014C870 (min with 1.0) and then 0x0014C850 (max
// with 0.0), both stored as floats; times 255 (the x87 product, stored as a float: FMUL by [0x001C4CCC] and FSTP), and
// rounded with 0x0014C690 (CVTSS2SI).
uint32_t channel(float value) {
    const float clamped = math::max_float(math::min_float(value, 1.0f), 0.0f);
    const float scaled = float(double(clamped) * 255.0);
    return uint32_t(math::round_float(scaled));
}

}  // namespace

// 0x000694A0..0x000694B7: CMP EAX,0x5E; JAE (unsigned); the float is FLD'd from the table, or from 0x001C43D0 (0.0).
float float_table_value(const FloatTable* self, uint32_t index) {
    if (index >= 0x5E) return 0.0f;
    return self->values[index];
}

void set_dword_at_04(uint8_t* object, uint32_t value) {
    *reinterpret_cast<uint32_t*>(object + 4) = value;
}

// 0x0006AD20..0x0006AE2B: all four channels are clamped first, then packed: (((a << 8 | b) << 8 | c) << 8) | d.
uint32_t pack_unit_colour4(const float* colour) {
    const uint32_t c0 = channel(colour[0]);
    const uint32_t c1 = channel(colour[1]);
    const uint32_t c2 = channel(colour[2]);
    const uint32_t c3 = channel(colour[3]);
    return (((c0 << 8 | c1) << 8 | c2) << 8) | c3;
}

// 0x0006AE30..0x0006AEFB.
uint32_t pack_unit_colour3(const float* colour) {
    const uint32_t c0 = channel(colour[0]);
    const uint32_t c1 = channel(colour[1]);
    const uint32_t c2 = channel(colour[2]);
    return ((c0 << 8 | c1) << 8) | c2;
}

// 0x00069E10..0x00069EF3.
uint32_t draw_view_scene(StageView* self, uint32_t /*unused*/, GuestAddr matrices) {
    // 0x00069E17..0x00069E2A: the device is entry [device_index] of the table at *(0x00251D7C) + 0x500; slot 0x0C
    // starts the scene. A negative result ends the function with it.
    const GuestAddr device = *xmem::host<GuestAddr>(global<GuestAddr>(kDeviceTablePointer) + 0x500 +
                                                    self->device_index * 4);
    const uint32_t begun = guest::call_stdcall(guest::virtual_target(device, 0x0C), {device});
    if (int32_t(begun) < 0) return begun;

    // 0x00069E35..0x00069E7F: slot 0x14 four times: (0, 0x0020C628, 1); (1, a pointer to three dwords {+0x74, 0, +0x7C}
    // on the original's stack, 1); (6, 0, 0x30); (7, 0, 3). The three dwords are an out-parameter buffer.
    uint32_t vector[3] = {self->viewport_x, 0, self->viewport_z};
    guest::call_stdcall(guest::virtual_target(device, 0x14), {device, 0, 0x0020C628, 1});
    guest::call_stdcall(guest::virtual_target(device, 0x14), {device, 1, 0, 1}, {guest::Scratch{2, vector, sizeof vector}});
    guest::call_stdcall(guest::virtual_target(device, 0x14), {device, 6, 0, 0x30});
    guest::call_stdcall(guest::virtual_target(device, 0x14), {device, 7, 0, 3});

    // 0x00069E82..0x00069ECD: push the matrix stack, then each matrix is loaded and set as transform 0x0B + n.
    matrix::push();
    GuestAddr matrix_address = matrices;
    uint32_t state = 0x0B;
    for (uint32_t n = 0; n < self->matrix_count; ++n) {   // the count is read again after each
        matrix::load(xmem::host<matrix::Matrix>(matrix_address));
        guest::call_stdcall(guest::virtual_target(device, 0x14), {device, state, 0, 2});
        state += 4;
        matrix_address += sizeof(matrix::Matrix);
    }
    matrix::pop();

    // 0x00069ED2..0x00069EEA: the target (+4) is given the dword that +0xC points at (slot 0x40), the scene counter
    // goes up, and slot 0x10 ends the scene; its EAX is the result.
    const GuestAddr target = self->target;
    const uint32_t handed = *xmem::host<uint32_t>(self->buffer);
    guest::call_stdcall(guest::virtual_target(target, 0x40), {target, handed});
    ++global<uint32_t>(kScenesDrawn);
    return guest::call_stdcall(guest::virtual_target(device, 0x10), {device});
}

}  // namespace game::stage
