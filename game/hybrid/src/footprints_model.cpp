#include "footprints_model.h"

#include <algorithm>

#include "footprints.h"
#include "footprints_support.h"
#include "game/global.h"
#include "model/model.h"
#include "task/task.h"

namespace game::footprints {
namespace {

using model::Emitter;

Emitter& emitter_at(xmem::GuestAddr address) {
    return *xmem::host<Emitter>(address);
}

// The emitter with chain id `id` among the children of the task at `manager`, as the original's walks find it (0: none).
xmem::GuestAddr find_emitter(xmem::GuestAddr manager, uint32_t id) {
    for (xmem::GuestAddr c = xmem::host<task::Task>(manager)->first_child.address(); c != 0;
         c = xmem::host<task::Task>(c)->next.address())
        if (emitter_at(c).chain_id == id) return c;
    return 0;
}

// The emitters of the chain that starts at `id`, in the order the original visits them, at most kMaxRegions + 1 (one past
// the regions a footprint holds marks it overflowed, which stops the A/B run, and a chain that loops ends there too).
template <typename Visit>
void walk_chain(xmem::GuestAddr manager, uint32_t id, Visit visit) {
    for (uint32_t steps = 0; steps <= Footprint::kMaxRegions; ++steps) {
        const xmem::GuestAddr emitter = find_emitter(manager, id);
        if (emitter == 0) return;
        visit(emitter);
        id = emitter_at(emitter).next_chain_id;
        if (id == 0) return;
    }
}

// The game's task 0xE8 (0x000128C0 on the manager), or 0.
xmem::GuestAddr game_manager() {
    return task::find_in_game(0xE8);
}

constexpr uint32_t kMaxSortEntries = 0x10000;   // more than the game's emitters hold; keeps a wild footprint a region

}  // namespace

void emitter_faded(const FootprintCall& call, Footprint& out) {
    next_matrix(call, out);
    out.add(call.ecx + uint32_t(offsetof(Emitter, visible_ticks)), 8);   // visible_ticks and alpha
}

void depths_filled(const FootprintCall& call, Footprint& out) {
    const Emitter& e = emitter_at(call.ecx);
    out.add(call.ecx + uint32_t(offsetof(Emitter, sorted_count)), 4);
    const uint32_t entries = std::min<uint32_t>(uint32_t(std::max(e.definition.capacity, 0)), kMaxSortEntries);
    if (entries == 0) return;
    if (e.sort_keys) out.add(e.sort_keys.address(), 4 * entries);
    if (e.sort_values) out.add(e.sort_values.address(), 4 * entries);
}

void depths_sorted(const FootprintCall& call, Footprint& out) {
    if (call.stack_count < 3) return;
    const Emitter& e = emitter_at(call.ecx);
    const int32_t low = int32_t(call.stack[1]), high = int32_t(call.stack[2]);
    if (high < low || uint32_t(high - low) >= kMaxSortEntries) return;
    const uint32_t entries = uint32_t(high - low) + 1;
    if (e.sort_keys) out.add(e.sort_keys.address() + 4 * uint32_t(low), 4 * entries);
    if (e.sort_values) out.add(e.sort_values.address() + 4 * uint32_t(low), 4 * entries);
}

void chain_positions_set(const FootprintCall& call, Footprint& out) {
    if (call.stack_count < 1) return;
    walk_chain(call.ecx, call.stack[0], [&](xmem::GuestAddr e) {
        out.add(e + uint32_t(offsetof(Emitter, definition) + offsetof(model::Definition, position)), sizeof(Vector3));
    });
}

void chain_directions_set(const FootprintCall& call, Footprint& out) {
    if (call.stack_count < 2) return;
    if (call.stack[1] != 0) out.add(call.stack[1], sizeof(Vector3));   // normalised in place
    walk_chain(call.ecx, call.stack[0], [&](xmem::GuestAddr e) {
        out.add(e + uint32_t(offsetof(Emitter, definition) + offsetof(model::Definition, direction)), sizeof(Vector3));
    });
}

void chain_blends_set(const FootprintCall& call, Footprint& out) {
    if (call.stack_count < 1) return;
    walk_chain(call.ecx, call.stack[0], [&](xmem::GuestAddr e) { out.add(e + uint32_t(offsetof(Emitter, blend_factor)), 4); });
}

void chain_keep_alives_set(const FootprintCall& call, Footprint& out) {
    if (call.stack_count < 1) return;
    // age (+0x14D0) through keep_alive (+0x1520): one region, which only adds the fields between that the call leaves alone.
    constexpr uint32_t kFrom = uint32_t(offsetof(Emitter, age));
    constexpr uint32_t kTo = uint32_t(offsetof(Emitter, keep_alive)) + 4;
    walk_chain(call.ecx, call.stack[0], [&](xmem::GuestAddr e) { out.add(e + kFrom, kTo - kFrom); });
}

void game_chain_positions_set(const FootprintCall& call, Footprint& out) {
    const xmem::GuestAddr manager = game_manager();
    if (manager == 0 || call.stack_count < 2) return;
    FootprintCall inner = call;
    inner.ecx = manager;
    chain_positions_set(inner, out);
}

void game_chain_directions_set(const FootprintCall& call, Footprint& out) {
    const xmem::GuestAddr manager = game_manager();
    if (manager == 0 || call.stack_count < 2) return;
    FootprintCall inner = call;
    inner.ecx = manager;
    chain_directions_set(inner, out);
}

void game_chain_cleared(const FootprintCall& call, Footprint& out) {
    const xmem::GuestAddr manager = game_manager();
    if (manager == 0) return;
    FootprintCall inner = call;
    inner.ecx = manager;
    chain_cleared(inner, out);
}

void sprite_quad_written(const FootprintCall& call, Footprint& out) {
    if (call.stack_count < 1) return;
    out.add(emitter_at(call.ecx).quad_vertices + call.stack[0] * 0x50u, 0x50);
}

void sprite_triangles_written(const FootprintCall& call, Footprint& out) {
    if (call.stack_count < 1) return;
    out.add(emitter_at(call.ecx).triangle_vertices + call.stack[0] * 0x90u, 0x90);
}

}  // namespace game::footprints
