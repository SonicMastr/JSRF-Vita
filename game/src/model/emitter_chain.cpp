// Chains of emitters (model.h): the emitters are children of one manager task (task id 0xE8), and each names the next of
// its chain by chain id (+0x170, +0x174, the fields task::ChainedTask names too). These functions set a field of every
// emitter of a chain, or kill them, and the cdecl wrappers find the manager first.
#include <cstring>

#include "game/global.h"
#include "math/math.h"
#include "model/emitter.h"
#include "model/model.h"
#include "task/task.h"

namespace game::model {
namespace {

constexpr int32_t kManagerTaskId = 0xE8;   // PUSH 0xE8 before every CALL 0x000128C0 of the wrappers
constexpr xmem::GuestAddr kNotFoundFlag = 0x00251DD4;   // set by 0x000609A0

// The first child of `parent` whose chain id is `id` (the walks of 0x000606C0 and its siblings: first_child, then next).
Emitter* find_emitter(task::Task* parent, uint32_t id) {
    for (task::Task* child = parent->first_child.get(); child != nullptr; child = child->next.get()) {
        Emitter* emitter = reinterpret_cast<Emitter*>(child);
        if (emitter->chain_id == id) return emitter;
    }
    return nullptr;
}

// Visits the emitters of the chain that starts at `id`: each found by its id, then the one its next_chain_id names, until a
// chain id is not found or the next is 0.
template <typename Visit>
void for_each_in_chain(task::Task* parent, uint32_t id, Visit visit) {
    for (;;) {
        Emitter* emitter = find_emitter(parent, id);
        if (emitter == nullptr) return;
        visit(emitter);
        id = emitter->next_chain_id;
        if (id == 0) return;
    }
}

// The manager the wrappers use: the game's task manager's task 0xE8, or null.
task::Task* game_manager() {
    const xmem::GuestAddr manager = task::find_in_game(kManagerTaskId);
    return manager == 0 ? nullptr : xmem::host<task::Task>(manager);
}

}  // namespace

void set_chain_position(task::Task* manager, uint32_t id, const Vector3* position) {
    for_each_in_chain(manager, id, [&](Emitter* emitter) { emitter->definition.position = *position; });
}

void set_chain_direction(task::Task* manager, uint32_t id, Vector3* direction) {
    for_each_in_chain(manager, id, [&](Emitter* emitter) {
        // 0x00060760: CALL 0x0014C410 with the argument vector as both output and input, for each emitter in turn (an
        // estimate of the reciprocal square root, so a second normalising differs from the first in the last bits).
        math::normalize(direction, direction);
        emitter->definition.direction = *direction;
    });
}

void set_chain_blend_factor(task::Task* manager, uint32_t id, uint32_t blend_factor_bits) {
    for_each_in_chain(manager, id, [&](Emitter* emitter) {
        // MOV EDX,[ESP+8]; MOV [EAX+0x151C],EDX: a dword move, so a NaN keeps its bits.
        static_assert(sizeof(emitter->blend_factor) == 4, "a dword");
        std::memcpy(&emitter->blend_factor, &blend_factor_bits, 4);
    });
}

void set_chain_keep_alive(task::Task* manager, uint32_t id, int32_t keep_alive) {
    for_each_in_chain(manager, id, [&](Emitter* emitter) {
        emitter->keep_alive = keep_alive;
        emitter->age = 0;
    });
}

uint32_t chain_missing(task::Task* manager, uint32_t id) {
    const uint32_t missing = find_emitter(manager, id) == nullptr ? 1u : 0u;
    global<uint32_t>(kNotFoundFlag) = missing;
    return missing;
}

void kill_chain(task::Task* manager, uint32_t id) {
    Emitter* emitter = find_emitter(manager, id);
    if (emitter == nullptr) return;
    // 0x00060833..: the rest of the chain is killed first (when the next id names an emitter), then this one and its
    // children.
    const uint32_t next = emitter->next_chain_id;
    if (next != 0 && find_emitter(manager, next) != nullptr) kill_chain(manager, next);
    task::kill(&emitter->task);
    task::kill_list(emitter->task.first_child.get());
}

void kill_kind(task::Task* manager, int32_t kind) {
    // 0x00060880: the next sibling is read before the chain is killed, as the kill may take the emitter out of the list.
    task::Task* child = manager->first_child.get();
    while (child != nullptr) {
        Emitter* emitter = reinterpret_cast<Emitter*>(child);
        task::Task* next = child->next.get();
        if (emitter->kind == kind) kill_chain(manager, emitter->chain_id);
        child = next;
    }
}

void kill_all_chains(task::Task* manager) {
    for (task::Task* child = manager->first_child.get(); child != nullptr;) {
        Emitter* emitter = reinterpret_cast<Emitter*>(child);
        // 0x000608C0: the first emitter of the manager's list that has this emitter's chain id (this one, or an earlier
        // duplicate), whose chain and children are killed.
        Emitter* first = find_emitter(manager, emitter->chain_id);
        if (first != nullptr) {
            const uint32_t next = first->next_chain_id;
            if (next != 0 && find_emitter(manager, next) != nullptr) kill_chain(manager, next);
            task::kill(&first->task);
            task::kill_list(first->task.first_child.get());
        }
        // The next sibling is read after the kills: they leave the tree's links alone.
        child = child->next.get();
    }
}

void set_game_chain_position(uint32_t id, const Vector3* position) {
    if (task::Task* manager = game_manager()) set_chain_position(manager, id, position);
}

void set_game_chain_direction(uint32_t id, Vector3* direction) {
    if (task::Task* manager = game_manager()) set_chain_direction(manager, id, direction);
}

void clear_game_chain(uint32_t id) {
    if (task::Task* manager = game_manager()) task::clear_chain(manager, id);
}

void kill_game_chain(uint32_t id) {
    if (task::Task* manager = game_manager()) kill_chain(manager, id);
}

void kill_game_kind(int32_t kind) {
    if (task::Task* manager = game_manager()) kill_kind(manager, kind);
}

void kill_game_chains() {
    if (task::Task* manager = game_manager()) kill_all_chains(manager);
}

}  // namespace game::model
