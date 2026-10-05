# M4c exploration: where the game saves (2026-10-05)

Exploration for the save round trip that M4b-D1 split out of M4b. It used deterministic unpaced runs (spec M4b-D3)
from a warm `--userdata` snapshot, with input scripts that extend `tests/integration/inputs/new_game.txt`. Probe frames
were written outside the repository and looked at, and a `--dump-frame` dump was read at the pad table. No image is
committed; this note describes what the frames show.

## Findings

- **Frame and poll numbers.** Frames and polls drift apart from the title onwards. In the garage, frame = poll − 269
  (hash log: frame 3440 = tick 3706, and poll = tick + 3). A press meant for a menu has to be timed by the tick, not
  by the frame.
- **Static (Ghidra, read-only).**
  - The save/load screen is one task (factory 0x681C0, tick 0x67E90). Its state 4 saves: 0x678B0 scrambles the block
    with RNG1 keys (0x3AB60), then the writer 0x46E20 does XCreateSaveGame OPEN_ALWAYS and writes `JSRFDATA.SAV`.
    Its state 5 loads (0x67940).
  - The task's own menu input (0x689A0) moves on a fresh press of the D-pad or stick, or auto-repeats once a direction
    has been held for more than 15 ticks.
  - It is opened from 0x78CC0 (case 2, after scanning the slots with 0x470C0), from the title-area menus
    (0x75E90 Load Game, 0x7D255) and from 0x7C427.
- **Input reaches the game.** While D-pad DOWN is held, the pad table at 0x251DE0 shows the raw and held masks as
  0x2000, as survey §1.2 predicts. On the title, holding DOWN for 80 polls moves the selection (New Game → VS Mode,
  then round to New Game again). A 10 to 15-poll press that lands while a menu is still animating in is lost, because
  the edge has already passed and the repeat needs more than 15 ticks. Scripts that navigate menus must hold
  directions for 20 polls or more, or press after the menu has settled.
- **The pause screen in the first garage visit.** START opens the map screen. The selection sits on the green "return
  to game" arrow, and the other three icons (a figure, a folder, a book) are drawn dark. None of these move the
  selection: D-pad UP, DOWN, LEFT or RIGHT and left-stick up, held for up to 100 polls; X, Y, White, Black. A returns to
  the game. The likely reading is that these entries stay locked while the game is still in its opening tutorial
  (Corn's introduction in the GG's Garage, followed by the first talk with another character, which the stick reaches).
- **No save during this stretch.** Up to about 100 virtual seconds into New Game, the game only probes
  `U:\99271B32E8BB\SaveMeta.xbx` (0xC000003A, no save). Nothing writes `JSRFDATA.SAV`.

## Consequence

The first save needs a gameplay script through the opening tutorial at least. That script belongs with the
playthrough work of M8 (umbrella spec §11: "the game can be finished start to end"), so the save round trip moves into
M8 (decision recorded in the umbrella spec's M4 row). The deterministic mode of M4b makes such a script repeatable, and
`--dump-frame` with the pad-table offsets above is the way to check what the game read.
