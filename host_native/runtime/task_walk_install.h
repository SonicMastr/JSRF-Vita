#pragma once
#include <cstdint>
#include <string>

namespace native {
// Which of the native task-tree walks (task_walk.h, plan M18 T6.5) install_task_walks put in place.
struct TaskWalks {
    bool draw = false;          // 0x000110A0
    bool update = false;        // 0x00011070
    bool late_update = false;   // 0x00011D00
    int late_update_others = 0; // of the four other late walks, 0x00011DA0, 0x00011E40, 0x00011EE0, 0x00011F80
};

// Installs the native task-tree walks, once at startup, after the game rows are selected and before guest threads
// start (spec M16-D16's rules for native hot paths, plan M18 T6.5). Each walk is installed on its own:
// - the draw walk 0x000110A0 binds seven decompiled rows at compile time (matrix::push, pop and translate_by, and the
//   sort list's clear_sort_list, first_sorted, append_sorted and sort_descending), the update walk 0x00011070 and the
//   late update walk 0x00011D00 one each (matrix::load_identity); a walk is skipped when one of its rows is not the
//   selected game row (so --replacements none keeps every translation);
// - a walk is skipped when another override already owns its entry;
// - the two that recurse call themselves through their own slots, and the late update walk calls the translated
//   0x00011B90 through its slot, each read at every call; the task methods go through call_indirect;
// - with the late update walk, the four other late walks (task_walk::kLateWalks, the same body with another method)
//   go in where the translation has them with a slot and a bare RET, and are skipped silently where it does not.
// All three are skipped while a write observer is installed (the bodies write guest memory directly). Fails (false,
// with `error`, before any slot changes) when a selected walk's translation lacks an entry, a slot or the original's
// RET n: RET 0x1C at 0x000110A0, RET at 0x00011070 and 0x00011D00, RET 4 at 0x00011B90 (the update walks need all
// three). A second call with a body installed reports it installed. The selected rows and the null write hook must
// stay as they are until clear_overrides, which puts the translations back.
bool install_task_walks(TaskWalks& installed, std::string& error);

// Spec M19-D4: a host function the late walks call before they delete a killed task (the join with an overlapped draw
// job). Null (the default) calls nothing. Set before guest threads start.
using TaskDeleteHook = void (*)();
void set_task_delete_hook(TaskDeleteHook hook);

// Spec M19-D8 checkpoint 1b: a host function the draw thread's walks call before the first emitter task's draw method
// (0x00064E30, the +0xC slot of the vtable at 0x001CB040) of a job. It parks the draw thread until the update is idle (see
// draw_part2_gate in draw_overlap.h). Null (the default) calls nothing. Set before guest threads start.
using DrawGateHook = void (*)();
void set_draw_gate_hook(DrawGateHook hook);

// Spec M19-D10: a host function the game thread's walks call before a task method that reads words the draw of the open job writes (the
// draw -> update dependencies, the census's reverse class: the H class's two methods, which read the flags its draw sets, and the E class's
// (vtable 0x001CD838) two, which read records its draw writes in pass 0x8). Called with the method's address. It waits for the draw to have
// written them. Null (the default) calls nothing. Set before guest threads start.
using ReverseGateHook = void (*)(uint32_t method);
void set_reverse_gate_hook(ReverseGateHook hook);
// The draw thread's walks call this when an outermost draw walk begins, with its flags mask (the pass: 0x4, 0x8, ... 0x20000).
using DrawPassStartHook = void (*)(uint32_t pass);
void set_draw_pass_start_hook(DrawPassStartHook hook);
// The passes (flags masks, ORed) in which the H class's draw method (0x000BDFD0) ran on the walks since the hook was set (a count of where the
// reverse gate's pass must lie).
uint32_t h_draw_pass_mask();
}  // namespace native
