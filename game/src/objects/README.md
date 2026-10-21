# Object classes (0x000AD000-0x000C4000)

Spec M20, batch "objects". The window holds the game's object code between the stage and the render library: task
classes with their constructors, destructors and update/draw methods, in source-file order. What each class is was read
from its code; the names say what the code does with a field, not what the object is in the game.

| File | Contents |
|---|---|
| `objects.h` | the structs (`AnchorTable`, `HostedMember`, `MemberHost`, `RecordTask`, ...), constants and declarations |
| `members.cpp` | the member host (0x000C39E0 update, 0x000C3A20 late update, 0x000C3A60 draw), its members (0x000C2480, 0x000C2AA0, 0x000C2560, the frame-stepping states 0x000C30C0, 0x000C3350, 0x000C33C0) and the anchor table's gather (0x000C3BE0) |
| `records.cpp` | the task-table loops 0x000B1290, 0x000B12D0, 0x000B5E70 |
| `tracks.cpp` | the key-frame track interpolation 0x000B45A0 and the peer ranking 0x000B3F40 |
| `misc.cpp` | 0x000AD340, 0x000B9B50, 0x000B9C20, 0x000C1300, 0x000C1F20 |
| `float_copy.h` | a float copied through the x87 (FLD; FSTP) quiets a signalling NaN; a MOV keeps it |

## The member host and its members

A task (vtable 0x001CDD60; update +4 = 0x000C39E0, late update +8 = 0x000C3A20, draw +0xC = 0x000C3A60) owns a linked
list of members (first +0x44, next +0xC8) of the classes with vtables 0x001CDC60, 0x001CDCB0 and 0x001CDCF8. The host
runs a member's update (slot +0x28) when its depth (+0x48) is under 400.0, its late update (slot +0x2C) when the depth is
at most 400.0 and flag 1 is set and flag 2 clear, and draws in three passes (slots +0x30, +0x38, +0x3C; the later two only
for `pass_kind` 2 and not hidden; the third only up to depth 50.0), each draw inside a matrix push and pop, with the
render device wrapper's state calls (slot +0x128: 0x306 = 0, then 0x302 = 0x303) between the passes.

A member keeps a state in +0x34, and its update (0x000C2480) calls the vtable slot `state * 4`: slots 0-8 of the member
classes are the state handlers (0x000C2630 is state 0, the initialisation). The original reaches them through the table
at 0x00215E50 of nine tail-jump thunks (`MOV EAX,[ECX]; JMP [EAX + n * 4]`, 0x000C2F50..0x000C2FB0, 0x000C2F30,
0x000C2F40); the decompiled update calls the vtable slot itself, which is the same function the thunk reaches, so the
thunk's own samples go. The thunks are shared with the tables of other classes (0x00216398, 0x0021718C, 0x002174BC, ...)
that call some of them with stack arguments, so they get no rows (a row of one convention would pop the wrong number of
bytes for the other callers).

The anchor table at `*0x00257CEC` (up to four anchors from the game's tasks 0x2C-0x2F: position, range, three angles and a
direction) is what every member measures itself against (nearest anchor, "faces the anchor").

## Decompiled

| Row | Address | Convention | Checked |
|---|---|---|---|
| `update_members` | 0x000C39E0 | fastcall | lockstep-only (virtual calls) |
| `late_update_members` | 0x000C3A20 | fastcall | lockstep-only |
| `draw_members` | 0x000C3A60 | thiscall | no row: the native billboard group owns the slot (unit-tested only) |
| `gather_anchors` | 0x000C3BE0 | fastcall | A/B |
| `update_member` | 0x000C2480 | fastcall | lockstep-only |
| `member_faces_anchor` | 0x000C2AA0 | fastcall | A/B |
| `draw_member` | 0x000C2560 | fastcall | lockstep-only (draws) |
| `advance_frame_wrapping` | 0x000C30C0 | fastcall | A/B |
| `advance_frame_to_end` | 0x000C3350 | fastcall | A/B |
| `advance_frame_when_flagged` | 0x000C33C0 | fastcall | A/B |
| `update_records` | 0x000B1290 | fastcall | lockstep-only (handler table) |
| `late_update_records` | 0x000B12D0 | fastcall | lockstep-only |
| `update_wide_records` | 0x000B5E70 | fastcall | lockstep-only |
| `interpolate_track` | 0x000B45A0 | thiscall (RET 0xC) | lockstep-only |
| `peer_outranks` | 0x000B3F40 | thiscall (RET 4) | A/B |
| `accumulate_travel` | 0x000AD340 | fastcall | A/B |
| `classify_view_depth` | 0x000B9B50 | cdecl | lockstep-only (the device's slot +0x9C) |
| `find_node_by_countdown` | 0x000B9C20 | cdecl | A/B |
| `rotate_unit_vector` | 0x000C1300 | stdcall (RET 8) | A/B |
| `turn_toward` | 0x000C1F20 | stdcall (RET 0xC) | A/B |

Unit tests: `tests/game/test_objects_members.cpp` and `tests/game/test_objects_misc.cpp`, on a recording guest-call fake
(`tests/game/objects_fixture.h`).

## Out-parameter locals of guest calls

`interpolate_track` and `classify_view_depth` pass the address of a local of the original's to a virtual method that
fills it in. A host local has no guest address, so the call names it as a `game::guest::Scratch` (guest.h): the service
reserves a block on the thread's guest stack, copies the local in, patches the argument, and copies it back.
