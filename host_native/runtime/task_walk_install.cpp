#include "task_walk_install.h"
#include "object_snapshot.h"

#include "overrides.h"
#include "task_walk.h"
#include "typed_game_row.h"

#include <game/recomp/runtime.h>

#include "matrix/matrix.h"
#include "task/task.h"

#include <atomic>
#include <cstddef>
#include <xmem/thread_tag.h>
#include <cstdio>
#include <cstring>

namespace native {
namespace {
using game::recomp::Cpu;
using game::recomp::DispatchEntry;
using xkrnl::CallConv;

// The decompiled rows the walks call, with the portable function and convention of each one's row in
// game/overrides/{matrix,task}.inc. A body calls each through its typed bridge, so a helper whose selected row is
// anything else (a different function or shape, a plain adapter, another owner) keeps that walk's translation.
template <uint32_t Address>
struct Helper;
#define TASK_WALK_HELPER(address, function, convention)            \
    template <>                                                    \
    struct Helper<address> {                                       \
        static constexpr auto entry = &function;                   \
        static constexpr auto callconv = CallConv::convention;     \
    };
TASK_WALK_HELPER(0x001BA8A0, game::matrix::load_identity, Cdecl)
TASK_WALK_HELPER(0x001BA9C0, game::matrix::push, Cdecl)
TASK_WALK_HELPER(0x001BAA50, game::matrix::pop, Cdecl)
TASK_WALK_HELPER(0x001BAAA0, game::matrix::translate_by, Fastcall)
TASK_WALK_HELPER(0x000129D0, game::task::clear_sort_list, Fastcall)
TASK_WALK_HELPER(0x000129F0, game::task::first_sorted, Fastcall)
TASK_WALK_HELPER(0x00012A00, game::task::append_sorted, Thiscall)
TASK_WALK_HELPER(0x000131A0, game::task::sort_descending, Fastcall)
#undef TASK_WALK_HELPER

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

// The slots the bodies call through, written at installation before guest threads start: the walks that recurse call
// their own, and the late walks call the translated 0x00011B90's.
constexpr size_t kLateWalkCount = sizeof task_walk::kLateWalks / sizeof task_walk::kLateWalks[0];
game::recomp::Function* g_update_slot = nullptr;
game::recomp::Function* g_late_slots[kLateWalkCount] = {};
game::recomp::Function* g_delete_children_slot = nullptr;
TaskDeleteHook g_delete_hook = nullptr;
DrawGateHook g_gate_hook = nullptr;
ReverseGateHook g_reverse_gate_hook = nullptr;
DrawPassStartHook g_pass_start_hook = nullptr;
// The H class's (vtable 0x001CDAE0) update (+4) and late update (+8) methods: both read the flags +0x98 and +0x9C that its draw method
// 0x000BDFD0 writes (spec M19-D10).
constexpr uint32_t kHUpdate = 0x000BDBA0, kHLateUpdate = 0x000BDE30, kHDraw = 0x000BDFD0;
// The E class's (vtable 0x001CD838) update (+4) and late update (+8): they load the records its draw (0x000B2D20) writes in pass 0x8.
constexpr uint32_t kEUpdate = 0x000B1290, kELateUpdate = 0x000B12D0;
std::atomic<uint32_t> g_h_draw_passes{0};
thread_local uint32_t t_draw_pass = 0;
constexpr uint32_t kEmitterDraw = 0x00064E30;   // the emitter tasks' draw method (the vtable 0x001CB040's +0xC)

constexpr size_t late_walk_index(uint32_t address) {
    for (size_t i = 0; i < kLateWalkCount; ++i)
        if (task_walk::kLateWalks[i] == address) return i;
    return kLateWalkCount;
}

template <uint32_t Target>
game::recomp::Function* slot_of() {
    if constexpr (Target == task_walk::kUpdateWalk) return g_update_slot;
    else if constexpr (late_walk_index(Target) < kLateWalkCount) return g_late_slots[late_walk_index(Target)];
    else {
        static_assert(Target == task_walk::kDeleteChildren, "a walk calls only these through their slots");
        return g_delete_children_slot;
    }
}

// The original's CALL: its return address on the guest stack, as the generated macros push it.
JSRF_TASK_WALK_INLINE void push_return(Cpu& c, uint32_t ret) {
    c.esp -= 4;
    std::memcpy(xmem::host<uint8_t>(c.esp), &ret, sizeof ret);
}

struct Calls {
    // A decompiled helper: its typed bridge, which leaves the guest stack and registers as the hybrid host's
    // register-keeping entry does (spec M14-D10, M18-D7 T5.1).
    template <uint32_t Target, uint32_t Return>
    static void direct(Cpu& c) {
        push_return(c, Return);
        using H = Helper<Target>;
        run_typed_game_row<H::entry, H::callconv>(c);
    }
    // A translated call of a function by its address: whatever its slot holds now (the native walk itself once it is
    // installed there).
    template <uint32_t Target, uint32_t Return>
    static void slot(Cpu& c) {
        push_return(c, Return);
        (*slot_of<Target>())(c);
    }
    // CALL [cell]: x86 reads the operand, then pushes the return address (JSRF_RC_CALL_INDIRECT's order since M18
    // T5.3, fixture call_below_stack), and the call goes through call_indirect_at_site as the translation's do.
    static void indirect(Cpu& c, uint32_t ret, uint32_t cell) {
        const uint32_t target = game::recomp::load32(cell);
        // Before an emitter draw: the update must be idle before any emitter is drawn (spec M19-D8 checkpoint 1b).
        if (target == kEmitterDraw && g_gate_hook) g_gate_hook();   // the hook is the overlap's (draw thread only) or the serial census's
        // (Spec M19-D8: the copied classes' draw methods get their copy as this from their own slots, object_snapshot.h.)
        if (target == kHDraw && t_draw_pass) g_h_draw_passes.fetch_or(t_draw_pass, std::memory_order_relaxed);
        if ((target == kHUpdate || target == kHLateUpdate || target == kEUpdate || target == kELateUpdate) && g_reverse_gate_hook)
            g_reverse_gate_hook(target);   // (before the return address is pushed: it may wait)
        push_return(c, ret);
        game::recomp::call_indirect_at_site(c, target);
    }
    // Spec M19-D4: the join before a late walk deletes a task, when the draw thread may be running.
    static void deleting(Cpu&) {
        if (g_delete_hook) g_delete_hook();
    }
};

thread_local int t_draw_walk_depth = 0;
void native_draw_walk(Cpu& c) {
    if (!g_pass_start_hook) {
        task_walk::draw_walk<Calls>(c);
        return;
    }
    const uint32_t pass = game::recomp::load32(c.esp + 4);   // [0], the flags mask: the pass (the return address is at [esp])
    const bool outermost = t_draw_walk_depth++ == 0;
    if (outermost) {
        t_draw_pass = pass;
        g_pass_start_hook(pass);
    }
    task_walk::draw_walk<Calls>(c);
    --t_draw_walk_depth;
    if (outermost) t_draw_pass = 0;
}
void native_update_walk(Cpu& c) { task_walk::update_walk<Calls>(c); }
template <size_t I>
void native_late_walk(Cpu& c) {
    task_walk::late_update_walk<Calls, task_walk::kLateWalks[I], task_walk::kLateMethods[I]>(c);
}
constexpr game::recomp::Function kNativeLateWalks[] = {&native_late_walk<0>, &native_late_walk<1>, &native_late_walk<2>,
                                                       &native_late_walk<3>, &native_late_walk<4>};
static_assert(sizeof kNativeLateWalks / sizeof kNativeLateWalks[0] == kLateWalkCount, "one body per late walk");

const DispatchEntry* find_entry(uint32_t address) {
    size_t count = 0;
    const DispatchEntry* entries = game::recomp::dispatch_entries(&count);
    for (size_t i = 0; i < count; ++i)
        if (entries[i].address == address) return &entries[i];
    return nullptr;
}

// The dispatch entry of a function the walks replace or call by address, when the translation has it with a function,
// a non-null slot and the original's RET n; otherwise null, with `error` naming it.
const DispatchEntry* usable_entry(uint32_t address, uint32_t ret_bytes, std::string& error) {
    const DispatchEntry* entry = find_entry(address);
    if (!entry || !entry->function || !entry->slot || !*entry->slot || entry->ret_bytes != ret_bytes) {
        char text[160];
        std::snprintf(text, sizeof text,
                      "native task walks require the translation of 0x%08X with a slot and RET %u", address, ret_bytes);
        error = text;
        return nullptr;
    }
    return entry;
}

// Puts `native` in the walk's slot unless another override owns it; `installed` when the body is there after the call.
bool install_one(const DispatchEntry& entry, game::recomp::Function native, bool& installed, std::string& error) {
    installed = false;
    if (*entry.slot == native) {
        installed = true;
        return true;
    }
    if (*entry.slot != entry.function) return true;   // another override owns it
    if (!override_with_function(entry.address, native)) {
        error = "native task walks: no writable translated slot";
        return false;
    }
    installed = true;
    return true;
}
}  // namespace

bool install_task_walks(TaskWalks& installed, std::string& error) {
    installed = TaskWalks{};
    error.clear();
    if (game::recomp::g_write_hook) return true;
    const bool draw =
        all_selected<0x001BA9C0, 0x001BAA50, 0x001BAAA0, 0x000129D0, 0x000129F0, 0x00012A00, 0x000131A0>();
    const bool update = helper_selected<0x001BA8A0>();

    // Every entry a selected walk needs, checked before any slot changes: 0x000110A0 pops 0x1C argument bytes (seven
    // dwords), 0x00011070 and 0x00011D00 none (bare RET), 0x00011B90 four.
    const DispatchEntry* draw_entry = nullptr;
    const DispatchEntry* update_entry = nullptr;
    const DispatchEntry* late_update_entry = nullptr;
    const DispatchEntry* delete_children_entry = nullptr;
    if (draw && !(draw_entry = usable_entry(task_walk::kDrawWalk, 0x1C, error))) return false;
    if (update) {
        if (!(update_entry = usable_entry(task_walk::kUpdateWalk, 0, error))) return false;
        if (!(late_update_entry = usable_entry(task_walk::kLateUpdateWalk, 0, error))) return false;
        if (!(delete_children_entry = usable_entry(task_walk::kDeleteChildren, 4, error))) return false;
        g_update_slot = update_entry->slot;
        g_late_slots[0] = late_update_entry->slot;
        g_delete_children_slot = delete_children_entry->slot;
    }
    if (draw && !install_one(*draw_entry, &native_draw_walk, installed.draw, error)) return false;
    if (update && !install_one(*update_entry, &native_update_walk, installed.update, error)) return false;
    if (update && !install_one(*late_update_entry, kNativeLateWalks[0], installed.late_update, error)) return false;
    // The four other late walks (spec M19-D4): each where the translation has it as 0x00011D00 is (a slot, bare RET),
    // and skipped otherwise, without an error.
    if (update) {
        for (size_t i = 1; i < kLateWalkCount; ++i) {
            const DispatchEntry* entry = find_entry(task_walk::kLateWalks[i]);
            if (!entry || !entry->function || !entry->slot || !*entry->slot || entry->ret_bytes != 0) continue;
            g_late_slots[i] = entry->slot;
            bool one = false;
            if (!install_one(*entry, kNativeLateWalks[i], one, error)) return false;
            if (one) ++installed.late_update_others;
        }
    }
    return true;
}

void set_task_delete_hook(TaskDeleteHook hook) {
    g_delete_hook = hook;
}

void set_draw_gate_hook(DrawGateHook hook) {
    g_gate_hook = hook;
}

void set_reverse_gate_hook(ReverseGateHook hook) {
    g_reverse_gate_hook = hook;
}

void set_draw_pass_start_hook(DrawPassStartHook hook) {
    g_pass_start_hook = hook;
}

uint32_t h_draw_pass_mask() {
    return g_h_draw_passes.load(std::memory_order_relaxed);
}
}  // namespace native
