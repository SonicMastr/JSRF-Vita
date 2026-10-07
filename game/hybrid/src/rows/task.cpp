// game::replacements()'s rows for one area (spec M12-D9):
// the task system, the root class and the task manager (game/src/task/).
#include "rows/rows.h"

#include "footprints.h"
#include "footprints_support.h"
#include "task/task.h"

namespace game::rows {
namespace {

// Why A/B cannot compare kill_list: it marks and unlinks every task of a subtree, which no footprint of at most
// Footprint::kMaxRegions regions can bound. integration_diff's hash compare checks it.
constexpr const char* kTaskSubtree = "it kills a whole subtree of tasks, which no footprint can bound";

}  // namespace

std::vector<Replacement> task() {
    return {
        // The root class (task.cpp): its constructor and destructor, and its place in the tree.
        with_footprint(JSRF_REPLACE_THISCALL(0x00012100, task::construct, "538B5C240C568B"),
                       footprints::task_constructed),
        with_footprint(JSRF_REPLACE_FASTCALL(0x00011000, task::destroy, "8B512C85D28B"), footprints::task_destroyed),
        with_footprint(JSRF_REPLACE_THISCALL(0x00011B60, task::append_sibling, "8B4424048B5030"),
                       footprints::sibling_appended),
        with_footprint(JSRF_REPLACE_THISCALL(0x00012020, task::attach, "568BF18B4C24"), footprints::task_attached),
        // Killing (kill.cpp). Neither reads ECX, so both bind as stdcall: the callee pops its one argument either way.
        with_footprint(JSRF_REPLACE_STDCALL(0x00011BE0, task::kill, "568B7424088B"), footprints::task_killed),
        lockstep_only(JSRF_REPLACE_STDCALL(0x00011C20, task::kill_list, "568B74240885F657"), kTaskSubtree),
        // The manager (manager.cpp). 0x00012870, 0x00012890 and 0x000128C0 share their first 7 bytes
        // (MOV EAX,[ESP+4]; TEST EAX,EAX; JL) and first differ at the JL's displacement.
        with_footprint(JSRF_REPLACE_THISCALL(0x000127C0, task::set_value, "8B4424088B54240489"),
                       footprints::object_at_ecx<sizeof(task::TaskManager)>),
        with_footprint(JSRF_REPLACE_THISCALL(0x000127F0, task::schedule, "8B4424048B5004"),
                       footprints::task_scheduled),
        with_footprint(JSRF_REPLACE_THISCALL(0x00012840, task::unschedule, "8B4424048B48"),
                       footprints::task_unscheduled),
        with_footprint(JSRF_REPLACE_THISCALL(0x00012870, task::register_task, "8B44240485C07C12"),
                       footprints::object_at_ecx<sizeof(task::TaskManager)>),
        with_footprint(JSRF_REPLACE_THISCALL(0x00012890, task::unregister_task, "8B44240485C07C16"),
                       footprints::object_at_ecx<sizeof(task::TaskManager)>),
        with_footprint(JSRF_REPLACE_THISCALL(0x000128C0, task::find_task, "8B44240485C07C0A"), footprints::nothing),
        // Chains of children (chain.cpp).
        with_footprint(JSRF_REPLACE_THISCALL(0x000607B0, task::clear_chain, "8B5424048B41"),
                       footprints::chain_cleared),
    };
}

}  // namespace game::rows
