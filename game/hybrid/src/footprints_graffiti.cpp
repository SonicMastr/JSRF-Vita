// The A/B footprints of the graffiti rows (game/src/graffiti/, spec M9-D7): computed from the call's registers and
// stack before the original runs. The registry itself (0x002314B0) and the math result dword lie inside the game
// globals A/B compares; the spots, the queries and the spot tasks are on the heap.
#include "footprints.h"

#include <cstddef>

#include "game/global.h"
#include "graffiti/graffiti.h"

namespace game::footprints {
namespace {

// The spot of the key in the first stack argument, in the registry at ECX; nullptr when there is none.
const graffiti::Spot* spot_by_key(const FootprintCall& call) {
    if (call.ecx == 0 || call.stack_count < 1) return nullptr;
    return graffiti::find_spot(xmem::host<graffiti::Registry>(call.ecx), call.stack[0]);
}

}  // namespace

void query_queued(const FootprintCall& call, Footprint& out) {
    if (call.ecx == 0 || call.stack_count < 1) return;
    out.add(call.ecx, sizeof(graffiti::Registry));
    out.add(xmem::host<graffiti::Registry>(call.ecx)->queries.last_link, 4);
    out.add(call.stack[0] + uint32_t(offsetof(graffiti::PositionQuery, found_key)), 0x10);
}

void spot_active_by_key(const FootprintCall& call, Footprint& out) {
    if (const graffiti::Spot* spot = spot_by_key(call))
        out.add(xmem::guest(spot) + uint32_t(offsetof(graffiti::Spot, active)), 4);
}

void spot_position_by_key(const FootprintCall& call, Footprint& out) {
    if (const graffiti::Spot* spot = spot_by_key(call))
        out.add(xmem::guest(spot) + uint32_t(offsetof(graffiti::Spot, position)), sizeof(Vector3));
}

void spot_task_tracked(const FootprintCall& call, Footprint& out) {
    if (call.ecx == 0) return;
    constexpr uint32_t kTable = uint32_t(offsetof(graffiti::SpotTask, entries));
    constexpr uint32_t kEnd = uint32_t(offsetof(graffiti::SpotTask, entry_count)) + 4;
    out.add(call.ecx + kTable, kEnd - kTable);   // the entries and the count
    // A new entry for a spot with more than 10 slots writes its slots past the entry (game/src/graffiti/spot_task.cpp).
    const graffiti::SpotTask& task = *xmem::host<graffiti::SpotTask>(call.ecx);
    if (task.entry_count >= 4) return;
    const graffiti::Spot* spot = graffiti::find_spot(&global<graffiti::Registry>(graffiti::kRegistry), task.spot_key);
    if (spot != nullptr && spot->slot_count > 10)
        out.add(call.ecx + 0xA8 + task.entry_count * 0x3C, spot->slot_count * 4);
}

}  // namespace game::footprints
