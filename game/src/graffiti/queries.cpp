// Answering the queued position queries (graffiti.h): 0x0003E9C0, which the main loop 0x000123E0 calls once a frame
// before it clears the queries (0x0003E9A0).
#include <cstddef>

#include "game/global.h"
#include "graffiti/graffiti.h"
#include "media/media.h"

namespace game::graffiti {
namespace {

// 0x0004A6F0 takes a media::Volume; a spot's volumes have draw::Volume's layout (six points, then six normals), the
// same 0x90 bytes, so the guest address is passed on as it is.
bool holds(xmem::GuestAddr volume, const PositionQuery& query) {
    return media::point_in_volume(&query.position, &global<media::Volume>(volume)) != 0;
}

}  // namespace

// 0x0003E9C0, thiscall with no stack argument. For each query (Registry::queries, through +0x18), the spots in list
// order:
// - a spot whose owner_id is the query's id is skipped (CMP EAX,[EDI+0x14]; JZ next spot);
// - with part_answers set, an active spot goes straight to its bounds test; an inactive one with a planes part that
//   holds the point sets found = 1 and found_key, and the search goes on (it falls through to the active test, which
//   an inactive spot fails);
// - an active spot whose bounds (+4) hold the point sets found_key (found is left alone) and ends the query's search.
// The point is the query itself: PUSH EDI is the Vector3 argument of 0x0004A6F0. active is read again after the planes
// test, as the original does (MOV EAX,[ESI+0xA0] at 0x0003EA33). Nothing reads EAX after the call (0x000124D2 loads
// ECX and calls 0x0006C6E0, which reads only ECX).
void answer_queries(Registry* self) {
    for (xmem::GuestAddr q = self->queries.first; q != 0; q = global<PositionQuery>(q).next) {
        PositionQuery& query = global<PositionQuery>(q);
        for (xmem::GuestAddr s = self->spots.first; s != 0; s = global<Spot>(s).next_spot) {
            const Spot& spot = global<Spot>(s);
            if (spot.owner_id == query.id) continue;
            if (spot.part_answers != 0 && spot.active == 0 && spot.planes != 0 && holds(spot.planes, query)) {
                query.found = 1;
                query.found_key = spot.key;
            }
            if (spot.active == 0) continue;
            if (holds(s + uint32_t(offsetof(Spot, bounds)), query)) {
                query.found_key = spot.key;
                break;
            }
        }
    }
}

}  // namespace game::graffiti
