#include "billboard_group_install.h"

#include "billboard_group.h"
#include "overrides.h"
#include "typed_game_row.h"

#include <game/recomp/runtime.h>

#include "math/math.h"
#include "matrix/matrix.h"

#include <cstddef>
#include <cstring>

namespace native {
namespace {
using game::recomp::Cpu;
using game::recomp::DispatchEntry;
using game::recomp::Function;
using xkrnl::CallConv;
namespace group = billboard_group;

// The six helpers the bodies call, with the portable function and convention of each one's row in
// game/overrides/{math,matrix}.inc. The bodies call each through its typed bridge, so a helper whose selected row is
// anything else (a different function or shape, a plain adapter, another owner) keeps all three translations.
template <uint32_t Address>
struct Helper;
#define BILLBOARD_HELPER(address, function, convention)            \
    template <>                                                    \
    struct Helper<address> {                                       \
        static constexpr auto entry = &function;                   \
        static constexpr auto callconv = CallConv::convention;     \
    };
BILLBOARD_HELPER(0x0014C7F0, game::math::absolute, Cdecl)
BILLBOARD_HELPER(0x001BA9C0, game::matrix::push, Cdecl)
BILLBOARD_HELPER(0x001BAA50, game::matrix::pop, Cdecl)
BILLBOARD_HELPER(0x001BAAA0, game::matrix::translate_by, Fastcall)
BILLBOARD_HELPER(0x001BAB20, game::matrix::transform_point, Fastcall)
BILLBOARD_HELPER(0x001BB330, game::matrix::rotate_y, Fastcall)
#undef BILLBOARD_HELPER

template <uint32_t Address>
bool helper_selected() {
    using H = Helper<Address>;
    return game_row_matches(Address, xkrnl::portable_adapter<H::entry, H::callconv>(),
                            xkrnl::portable_call_shape<H::entry, H::callconv>());
}

template <uint32_t... Address>
bool all_selected() {
    return (helper_selected<Address>() && ...);
}

// 0x000C2FE0's and 0x000C29C0's dispatch slots, kept at install: the bodies read them at each call.
Function* g_child_slot = nullptr;
Function* g_level_slot = nullptr;

void native_level(Cpu& c);
void native_draw_child(Cpu& c);

// The return address of a CALL, with no observer to call (the installer requires none).
void push_return(Cpu& c, uint32_t address) {
    c.esp -= 4;
    std::memcpy(xmem::host<uint8_t>(c.esp), &address, sizeof address);
}

struct Calls {
    template <uint32_t Target, uint32_t Return>
    static void direct(Cpu& c) {
        push_return(c, Return);
        if constexpr (Target == group::kLevel) {
            // 0x000C3000's CALL through 0x000C29C0's slot, read now, after the return address is pushed (the
            // generated direct-call macro's order): this install's body when the slot still holds it, else whatever
            // it holds.
            const Function level = *g_level_slot;
            if (level == &native_level)
                group::level<Calls>(c);
            else
                level(c);
        } else {
            // A helper row: its typed bridge, which leaves the guest stack and registers as the hybrid host's
            // register-keeping entry does (spec M14-D10).
            using H = Helper<Target>;
            run_unobserved_typed_game_row<H::entry, H::callconv>(c);
        }
    }
    // An indirect CALL, its return address pushed. call_indirect runs the function in the target's dispatch slot (or
    // a host function); for 0x000C2FE0, the children's +0x30 method (466 calls a tick in heavy and 816 in the stage,
    // all of them; plan Task T6.2), reading that slot here runs the same function without call_indirect's lookup,
    // and this install's body inline when the slot still holds it.
    static void indirect_entry(Cpu& c, uint32_t target) {
        if (target == group::kDrawChild) {
            const Function child = *g_child_slot;
            if (child == &native_draw_child)
                group::draw_child<Calls>(c);
            else
                child(c);
            return;
        }
        game::recomp::call_indirect(c, target);
    }
};

void native_level(Cpu& c) { group::level<Calls>(c); }
void native_draw_child(Cpu& c) { group::draw_child<Calls>(c); }
void native_draw_group(Cpu& c) { group::draw_group<Calls>(c); }

// The three entries, each with the original's RET n (0x000C2A62 RET 4, 0x000C306C RET, 0x000C3B3D RET 4) and the
// error a dispatch that cannot take its body reports.
struct Body {
    uint32_t address;
    uint32_t ret_bytes;
    Function function;
    const char* error;
};
const Body kBodies[] = {
    {group::kLevel, 4, &native_level,
     "native billboard group: 0x000C29C0 requires the original entry, a non-null slot and RET 4"},
    {group::kDrawChild, 0, &native_draw_child,
     "native billboard group: 0x000C2FE0 requires the original entry, a non-null slot and RET"},
    {group::kDrawGroup, 4, &native_draw_group,
     "native billboard group: 0x000C3A60 requires the original entry, a non-null slot and RET 4"},
};
constexpr size_t kBodyCount = sizeof kBodies / sizeof kBodies[0];
}  // namespace

bool install_billboard_group(bool& installed, std::string& error) {
    installed = false;
    error.clear();
    if (game::recomp::g_write_hook) return true;
    if (!all_selected<0x0014C7F0, 0x001BA9C0, 0x001BAA50, 0x001BAAA0, 0x001BAB20, 0x001BB330>()) return true;

    size_t count = 0;
    const DispatchEntry* entries = game::recomp::dispatch_entries(&count);
    const DispatchEntry* found[kBodyCount] = {};
    for (size_t i = 0; i < count; ++i)
        for (size_t b = 0; b < kBodyCount; ++b)
            if (entries[i].address == kBodies[b].address) found[b] = &entries[i];
    for (size_t b = 0; b < kBodyCount; ++b) {
        const DispatchEntry* e = found[b];
        if (!e || !e->function || !e->slot || !*e->slot || e->ret_bytes != kBodies[b].ret_bytes) {
            error = kBodies[b].error;
            return false;
        }
    }
    // The slots the bodies read at each call: this dispatch table's, which stays fixed until clear_overrides.
    g_level_slot = found[0]->slot;
    g_child_slot = found[1]->slot;
    // Each slot holds its translation or this install's body; anything else is another owner, which keeps all three.
    bool owned = true;
    for (size_t b = 0; b < kBodyCount; ++b) {
        const Function now = *found[b]->slot;
        if (now == kBodies[b].function) continue;
        owned = false;
        if (now != found[b]->function) return true;
    }
    if (owned) {
        installed = true;
        return true;
    }
    for (size_t b = 0; b < kBodyCount; ++b) {
        if (!override_with_function(kBodies[b].address, kBodies[b].function)) {
            error = kBodies[b].error;
            return false;
        }
    }
    installed = true;
    return true;
}
}  // namespace native
