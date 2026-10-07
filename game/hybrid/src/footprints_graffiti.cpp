// The A/B footprints of the graffiti rows (game/src/graffiti/, spec M9-D7): computed from the call's registers and
// stack before the original runs. The registry itself (0x002314B0) and the math result dword lie inside the game
// globals A/B compares; the spots, the queries and the spot tasks are on the heap.
#include "footprints.h"

#include <cstddef>

#include "draw/draw.h"
#include "game/global.h"
#include "graffiti/graffiti.h"
#include "matrix/matrix.h"
#include "task/task.h"

namespace game::footprints {
namespace {

// The spot of the key in the first stack argument, in the registry at ECX; nullptr when there is none.
const graffiti::Spot* spot_by_key(const FootprintCall& call) {
    if (call.ecx == 0 || call.stack_count < 1) return nullptr;
    return graffiti::find_spot(xmem::host<graffiti::Registry>(call.ecx), call.stack[0]);
}

// What place_spot (0x0003EA80) writes in `spot`: its bounds, its slots (one run: each slot's bounds and points, with the
// dwords between them it leaves alone), its points part's five points and direction, its planes part, its matrix part,
// and, for a matrix part, the matrix stack's next slot and its cell (the push and pop, as next_matrix names them).
void placed(const graffiti::Spot& spot, const FootprintCall& call, Footprint& out) {
    const xmem::GuestAddr address = xmem::guest(&spot);
    out.add(address + uint32_t(offsetof(graffiti::Spot, bounds)), uint32_t(sizeof(draw::Volume)));
    if (spot.slot_count != 0) out.add(spot.slots, spot.slot_count * uint32_t(sizeof(graffiti::SpotSlot)));
    if (spot.points != 0) out.add(spot.points, uint32_t(offsetof(graffiti::SpotPoints, unknown_0x48)));
    if (spot.planes != 0) out.add(spot.planes, uint32_t(sizeof(draw::Volume)));
    if (spot.matrix != 0) {
        out.add(spot.matrix, uint32_t(sizeof(matrix::Matrix)));
        next_matrix(call, out);
    }
}

// Adds `size` bytes at each of `addresses`: one region each, or, past the regions a footprint holds, one region from the
// lowest to the end of the highest, which only adds memory the call leaves alone.
template <typename Each>
void each_or_span(Each each, uint32_t size, Footprint& out) {
    uint32_t count = 0;
    xmem::GuestAddr low = 0xFFFFFFFF, high = 0;
    each([&](xmem::GuestAddr a) {
        ++count;
        if (a < low) low = a;
        if (a > high) high = a;
    });
    if (count == 0) return;
    if (count <= Footprint::kMaxRegions) each([&](xmem::GuestAddr a) { out.add(a, size); });
    else out.add(low, high - low + size);
}

// The group_value of each kind-0 member's task that the game's manager finds, as 0x0003EDA0 finds them.
void group_values(xmem::GuestAddr group_address, Footprint& out) {
    const graffiti::SpotGroup& group = global<graffiti::SpotGroup>(group_address);
    const auto each = [&](auto visit) {
        for (uint32_t i = 0; i < group.member_count; ++i) {
            const graffiti::GroupMember& member =
                global<graffiti::GroupMember>(group.members + i * uint32_t(sizeof(graffiti::GroupMember)));
            if (member.kind != 0) continue;
            const xmem::GuestAddr found = task::find_in_game(member.id);
            if (found != 0) visit(found + uint32_t(offsetof(graffiti::SpotTask, group_value)));
        }
    };
    each_or_span(each, 4, out);
}

}  // namespace

void queries_answered(const FootprintCall& call, Footprint& out) {
    if (call.ecx == 0) return;
    const graffiti::Registry& registry = global<graffiti::Registry>(call.ecx);
    const auto each = [&](auto visit) {
        for (xmem::GuestAddr q = registry.queries.first; q != 0; q = global<graffiti::PositionQuery>(q).next)
            visit(q + uint32_t(offsetof(graffiti::PositionQuery, found_key)));
    };
    each_or_span(each, 8, out);   // found_key and found
}

void spot_placed(const FootprintCall& call, Footprint& out) {
    if (call.stack_count < 1 || call.stack[0] == 0) return;
    placed(global<graffiti::Spot>(call.stack[0]), call, out);
}

void spot_placed_by_key(const FootprintCall& call, Footprint& out) {
    if (const graffiti::Spot* spot = spot_by_key(call)) placed(*spot, call, out);
}

void group_value_set(const FootprintCall& call, Footprint& out) {
    if (call.ecx != 0) group_values(call.ecx, out);
}

void group_value_set_by_id(const FootprintCall& call, Footprint& out) {
    if (call.stack_count < 1) return;
    const xmem::GuestAddr group = task::find_in_game(int32_t(call.stack[0]));
    if (group != 0) group_values(group, out);
}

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
