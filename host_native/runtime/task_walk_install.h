#pragma once
#include <string>

namespace native {
// Which of the native task-tree walks (task_walk.h, plan M18 T6.5) install_task_walks put in place.
struct TaskWalks {
    bool draw = false;          // 0x000110A0
    bool update = false;        // 0x00011070
    bool late_update = false;   // 0x00011D00
};

// Installs the native task-tree walks, once at startup, after the game rows are selected and before guest threads
// start (spec M16-D16's rules for native hot paths, plan M18 T6.5). Each walk is installed on its own:
// - the draw walk 0x000110A0 binds seven decompiled rows at compile time (matrix::push, pop and translate_by, and the
//   sort list's clear_sort_list, first_sorted, append_sorted and sort_descending), the update walk 0x00011070 and the
//   late update walk 0x00011D00 one each (matrix::load_identity); a walk is skipped when one of its rows is not the
//   selected game row (so --replacements none keeps every translation);
// - a walk is skipped when another override already owns its entry;
// - the two that recurse call themselves through their own slots, and the late update walk calls the translated
//   0x00011B90 through its slot, each read at every call; the task methods go through call_indirect.
// All three are skipped while a write observer is installed (the bodies write guest memory directly). Fails (false,
// with `error`, before any slot changes) when a selected walk's translation lacks an entry, a slot or the original's
// RET n: RET 0x1C at 0x000110A0, RET at 0x00011070 and 0x00011D00, RET 4 at 0x00011B90 (the update walks need all
// three). A second call with a body installed reports it installed. The selected rows and the null write hook must
// stay as they are until clear_overrides, which puts the translations back.
bool install_task_walks(TaskWalks& installed, std::string& error);
}  // namespace native
