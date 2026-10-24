#include "collision_gather_install.h"

#include "collision_gather.h"
#include "guest_memory.h"
#include "overrides.h"

#include <game/recomp/runtime.h>
#include <xkrnl/adapter.h>

#include "matrix/matrix.h"

#include <cstddef>

namespace native {
namespace {
using game::recomp::Cpu;
using xkrnl::CallConv;

constexpr uint32_t kCollisionGather = 0x000163D0;

// The six functions the body calls (collision_gather.cpp), in the order of g_helper_slots.
constexpr uint32_t kHelpers[6] = {0x001BA9C0, 0x001BA8F0, 0x001BABA0, 0x001BAA50, 0x0017C61D, 0x0017C54F};

// Guest memory ends with the kernel's arena (spec M14-D1); the kernel-state slot after it is not game memory.
static_assert(kArenaBase + kArenaBytes <= kGuestBlockEnd, "guest memory is the image and the arena");

// Whether the selected game row at `address` is `function` under `convention` (game/overrides/matrix.inc).
template <auto Function, CallConv Convention>
bool row_selected(uint32_t address) {
    return game_row_matches(address, xkrnl::portable_adapter<Function, Convention>(),
                            xkrnl::portable_call_shape<Function, Convention>());
}

bool matrix_rows_selected() {
    return row_selected<&game::matrix::push, CallConv::Cdecl>(0x001BA9C0) &&
           row_selected<&game::matrix::load, CallConv::Fastcall>(0x001BA8F0) &&
           row_selected<&game::matrix::transform_points, CallConv::Fastcall>(0x001BABA0) &&
           row_selected<&game::matrix::pop, CallConv::Cdecl>(0x001BAA50);
}

// Written at installation, before guest threads start; read by every call afterwards.
game::recomp::Function* g_helper_slots[6] = {};
collision_gather::Bindings g_bindings{};

// Bindings::call: the original's CALL (push the return address) to the helper's current slot, read now, as a
// translated direct call reads it.
void call_helper(Cpu& c, uint32_t target, uint32_t return_address) {
    c.esp -= 4;
    game::recomp::store32(c.esp, return_address);
    size_t helper = 0;
    switch (target) {
    case 0x001BA9C0: helper = 0; break;
    case 0x001BA8F0: helper = 1; break;
    case 0x001BABA0: helper = 2; break;
    case 0x001BAA50: helper = 3; break;
    case 0x0017C61D: helper = 4; break;
    case 0x0017C54F: helper = 5; break;
    default: game::recomp::stop(target, "the native collision gather called a function it does not bind");
    }
    (*g_helper_slots[helper])(c);
}

void native_collision_gather(Cpu& c) { collision_gather::run(c, g_bindings); }

const game::recomp::DispatchEntry* find_entry(uint32_t address) {
    size_t count = 0;
    const game::recomp::DispatchEntry* entries = game::recomp::dispatch_entries(&count);
    for (size_t i = 0; i < count; ++i)
        if (entries[i].address == address) return &entries[i];
    return nullptr;
}
}  // namespace

bool install_collision_gather(bool& installed, std::string& error) {
    installed = false;
    error.clear();
    if (!matrix_rows_selected()) return true;

    const game::recomp::DispatchEntry* entry = find_entry(kCollisionGather);
    // 0x000169C2 is RET (no argument bytes): the body pops only the return address.
    if (!entry || !entry->function || !entry->slot || !*entry->slot || entry->ret_bytes != 0) {
        error = "native collision gather requires the original 0x000163D0 entry with a slot and RET 0";
        return false;
    }
    game::recomp::Function* slots[6] = {};
    for (size_t i = 0; i < 6; ++i) {
        const game::recomp::DispatchEntry* helper = find_entry(kHelpers[i]);
        if (!helper || !helper->slot || !*helper->slot) {
            error = "native collision gather requires a translated slot for each of its six helpers";
            return false;
        }
        slots[i] = helper->slot;
    }
    if (*entry->slot == &native_collision_gather) {
        installed = true;
        return true;
    }
    if (*entry->slot != entry->function) return true;   // another override owns it

    for (size_t i = 0; i < 6; ++i) g_helper_slots[i] = slots[i];
    g_bindings.call = &call_helper;
    g_bindings.original = entry->function;
    g_bindings.guest_bytes = kArenaBase + uint32_t(kArenaBytes);
    if (!override_with_function(kCollisionGather, &native_collision_gather)) {
        error = "native collision gather has no writable translated slot";
        return false;
    }
    installed = true;
    return true;
}
}  // namespace native
