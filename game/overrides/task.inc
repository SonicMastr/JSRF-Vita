// The task area's decompiled functions, each overriding its original (spec M14-D11): one
// JSRF_ROW(convention, address, function, original's first bytes, footprint, lockstep-only reason) per
// function. The hybrid host's table expands it into replacements (game/hybrid/src/rows/task.cpp), the
// native host into adapters over the translation (host_native/runtime/game_overrides.cpp).
// The root class (task.cpp): its constructor and destructor, and its place in the tree.
JSRF_ROW(THISCALL, 0x00012100, task::construct, "538B5C240C568B", footprints::task_constructed, nullptr)
JSRF_ROW(FASTCALL, 0x00011000, task::destroy, "8B512C85D28B", footprints::task_destroyed, nullptr)
JSRF_ROW(THISCALL, 0x00011B60, task::append_sibling, "8B4424048B5030", footprints::sibling_appended, nullptr)
JSRF_ROW(THISCALL, 0x00012020, task::attach, "568BF18B4C24", footprints::task_attached, nullptr)
// Killing (kill.cpp). Neither reads ECX, so both bind as stdcall: the callee pops its one argument either way.
// kill_list first differs from collision::move_tree at its twelfth byte (JE +0x40, or +0x44).
JSRF_ROW(STDCALL, 0x00011BE0, task::kill, "568B7424088B4604", footprints::task_killed, nullptr)
JSRF_ROW(STDCALL, 0x00011C20, task::kill_list, "568B74240885F6578BF97440", nullptr, kTaskSubtree)
// The manager (manager.cpp). 0x00012870, 0x00012890 and 0x000128C0 share their first 7 bytes
// (MOV EAX,[ESP+4]; TEST EAX,EAX; JL) and first differ at the JL's displacement.
JSRF_ROW(THISCALL, 0x000127C0, task::set_value,
         "8B4424088B54240489",
         footprints::object_at_ecx<sizeof(task::TaskManager)>, nullptr)
JSRF_ROW(THISCALL, 0x000127F0, task::schedule, "8B4424048B5004", footprints::task_scheduled, nullptr)
JSRF_ROW(THISCALL, 0x00012840, task::unschedule, "8B4424048B483C85C974", footprints::task_unscheduled, nullptr)
JSRF_ROW(THISCALL, 0x00012870, task::register_task,
         "8B44240485C07C12",
         footprints::object_at_ecx<sizeof(task::TaskManager)>, nullptr)
JSRF_ROW(THISCALL, 0x00012890, task::unregister_task,
         "8B44240485C07C16",
         footprints::object_at_ecx<sizeof(task::TaskManager)>, nullptr)
JSRF_ROW(THISCALL, 0x000128C0, task::find_task, "8B44240485C07C0A", footprints::nothing, nullptr)
// The sort list (radix_pass.cpp): PUSH EBX; PUSH ESI; PUSH EDI; MOV EDI,ECX; LEA EAX,[EDI+0x7FB4].
JSRF_ROW(THISCALL, 0x00012A20, task::radix_pass_descending, "5356578BF98D87B4", footprints::radix_pass_sorted, nullptr)
// Around it (sort_list.cpp, plan M18 T6.5), as the draw walk 0x000110A0 calls them: empty, append, sort, read the head.
// The three methods with no stack argument bind as fastcall of the manager. 0x000129F0 is 7 bytes, whole with its RET.
JSRF_ROW(FASTCALL, 0x000129D0, task::clear_sort_list, "C781AC7F0000", (footprints::bytes_at_ecx<0x7FAC, 8>), nullptr)
JSRF_ROW(FASTCALL, 0x000129F0, task::first_sorted, "8B81AC7F0000C3", footprints::nothing, nullptr)
JSRF_ROW(THISCALL, 0x00012A00, task::append_sorted, "8B5424048D4240", footprints::sort_node_appended, nullptr)
JSRF_ROW(FASTCALL, 0x000131A0, task::sort_descending, "566A008BF1E8", footprints::radix_pass_sorted, nullptr)
// Chains of children (chain.cpp).
JSRF_ROW(THISCALL, 0x000607B0, task::clear_chain, "8B5424048B412885C07414EB038D4900399070010000740A8B403085C075F1C204", footprints::chain_cleared, nullptr)
