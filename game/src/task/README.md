# The task table

The object whose address is at 0x0022FCE0 (the survey's group 2, `docs/superpowers/notes/2026-10-06-m12-frontier-survey.md`), through which game code finds a task object by its id. Its other 20 methods in 0x000126D0-0x00012AC0 are not decompiled yet.

| File | Functions |
|---|---|
| `task.h` | The table (only the tasks' addresses at +0x98 so far) and the declarations |
| `task.cpp` | `find` (0x000128C0, thiscall: 1,411 call sites), and `find_in_game`, the call the game makes with the table at 0x0022FCE0 |

`find` was decompiled with the text batch (game/src/text/README.md), whose cdecl functions find the checkpoints (task 0x19B5) and the text printer (task 0x1166) through it. Its row is `game/hybrid/src/rows/task.cpp`; it only reads, so its footprint is `nothing`. The unit test is `tests/game/test_task_find.cpp`.
