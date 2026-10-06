// Placing a spot by the current matrix (graffiti.h): 0x0003EA80, and 0x0003F3D0, which finds the spot by its key and
// jumps there.
#include "draw/draw.h"
#include "game/global.h"
#include "graffiti/graffiti.h"
#include "matrix/matrix.h"

namespace game::graffiti {
namespace {

template <typename T>
T* at(xmem::GuestAddr address) {
    return xmem::host<T>(address);
}

}  // namespace

// 0x0003EA80, thiscall (RET 4): `self` is never read (ECX is only overwritten); the callers pass the registry. The
// definition is the spot's +0 copy, read once (MOV EDI,[ESI]); every other pointer is read again where the original
// reads it, the loop bound included (CMP EAX,[ESI+0x98] after each slot). In order:
// 1. the spot's bounds: 0x0004A750 (draw::transform_volume) of the definition's bounds;
// 2. each slot: its bounds (0x0004A750), then point_a and point_b through 0x001BAB20 (matrix::transform_point);
// 3. with a points part: its five points through 0x001BAB20, then its direction through 0x001BAC00
//    (matrix::transform_vector);
// 4. with a planes part: 0x0004A750;
// 5. with a matrix part: push (0x001BA9C0), current = the definition's matrix * current (0x001BADB0), store it in the
//    spot's (0x001BA950), pop (0x001BAA50).
// Each part is tested in the spot (+0xF4, +0xF8, +0xFC) and read from the definition (+0xAC, +0xB0, +0xB4). EAX is
// not read by either caller: 0x0003EE90 loads it next, and 0x0003F3D0's callers (0x00089D10, 0x000C1EA0) do not.
void place_spot(Registry* /*self*/, Spot* spot) {
    const SpotDefinition& definition = *at<SpotDefinition>(spot->definition);
    draw::transform_volume(&spot->bounds, &definition.bounds);
    for (uint32_t i = 0; i < spot->slot_count; ++i) {
        // The slot and its definition, found again for each call, as the original reloads [ESI+0x94] and [EDI+0x9C].
        const auto slot = [&] { return at<SpotSlot>(spot->slots + i * uint32_t(sizeof(SpotSlot))); };
        const auto source = [&] { return at<SlotDefinition>(definition.slots + i * uint32_t(sizeof(SlotDefinition))); };
        draw::transform_volume(&slot()->bounds, &source()->bounds);
        matrix::transform_point(&slot()->point_a, &source()->point_a);
        matrix::transform_point(&slot()->point_b, &source()->point_b);
    }
    if (spot->points != 0) {
        for (uint32_t k = 0; k < 5; ++k)
            matrix::transform_point(&at<SpotPoints>(spot->points)->points[k],
                                    &at<SpotPoints>(definition.points)->points[k]);
        matrix::transform_vector(&at<SpotPoints>(spot->points)->direction,
                                 &at<SpotPoints>(definition.points)->direction);
    }
    if (spot->planes != 0) draw::transform_volume(at<draw::Volume>(spot->planes), at<draw::Volume>(definition.planes));
    if (spot->matrix != 0) {
        matrix::push();
        matrix::multiply_left(at<matrix::Matrix>(definition.matrix));
        matrix::store(at<matrix::Matrix>(spot->matrix));
        matrix::pop();
    }
}

// 0x0003F3D0, thiscall (RET 4): 0x0003E720's lookup, inlined; a missing key returns (EAX 0, which no caller reads).
// A found spot replaces the key on the stack (MOV [ESP+4],EAX) and the code jumps to 0x0003EA80 with the same ECX.
void place_spot_by_key(Registry* self, uint32_t key) {
    Spot* spot = find_spot(self, key);
    if (spot != nullptr) place_spot(self, spot);
}

}  // namespace game::graffiti
