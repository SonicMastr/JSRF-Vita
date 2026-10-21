# Model data and the particle emitters (0x0005B000-0x00062000)

Spec M20, plan batch B5. Two groups of functions:

- the key-frame tracks the model walker (0x0005E9B0, a native host body, `host_native/runtime/model_walker.h`) and its
  helpers read: `tracks.cpp` samples a track set at a time (0x0005DC90), `euler.cpp` blends two sets of three 16-bit
  angles (0x0005D3B0, unit-tested, no row yet: the walker calls it through its slot), `frame.cpp` steps an animation
  frame with an unsigned count (0x0005DF50, a sibling of `motion::advance_frame`, 0x0005E030);
- the particle emitter (a task subclass, chain id at +0x170): its definition blend (`blend.cpp`, 0x00060E80), timelines
  (`timeline.cpp`, 0x000619D0 and 0x000613F0), depth sort (`emitter_sort.cpp`, 0x00061F10 and 0x00060470), per-frame work
  (`emitter_tick.cpp`: 0x000612D0, 0x0005FE80, 0x00060300, 0x00060A40), chains (`emitter_chain.cpp`: 0x000606C0-0x00060C90),
  sprite coordinates (`sprites.cpp`, 0x0005FAF0, 0x0005FC40), billboards (`billboards.cpp`, 0x00060010, 0x00060120), and
  `rotation.cpp` (0x00060220, the quaternion of an axis rotation; 0x0005FDB0, a perpendicular unit vector).

Every function here is x87 arithmetic at 53-bit precision (the CRT's `_controlfp(_PC_53)`, 0x0017DB1E); `fpu.h` holds
the shared conversions, and the tests use values where another grouping would round differently.

Not decompiled yet: the rest of the window's 66 closable functions. The material record (0x0005C840) and the model
walker (0x0005E9B0) are native host bodies and stay out. The batch was stopped on 2026-10-21 when the work turned to
moving draw production off the game thread.

Not reached by `new_game.txt` (so not A/B-compared by `integration_diff`; `tests/game/test_model_*.cpp` cover them):
`locate_pair`, the game-chain setters (`set_game_chain_position`, `set_game_chain_direction`, `clear_game_chain`),
`write_sprite_triangles`, the two billboard writers and `advance_frame_wide`.
