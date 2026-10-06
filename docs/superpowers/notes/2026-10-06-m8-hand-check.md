# M8 hand check: a person's playthrough (spec M8 §1 criterion 5, M8-D1)

**Status: pending.** No person has played the game through on the hybrid host yet. This note says what to check and
how to record it; add the results at the end, one section per session.

## Setup

- A `win-x86-release` build (`scripts\build.ps1 -Preset win-x86-release`), the game's `default.xbe` and its data folder
  (README, Getting the game files), an Xbox-style controller (SDL gamepad) or the keyboard (README, Input).
- A fresh `--userdata` folder outside the repository for a new playthrough; keep it between sessions so saves carry
  over. Keep `--log` outside the repository too: the log, `jsrf-crash.dmp` and `jsrf-stall-<n>.dmp` land beside it.
- Normal mode (no `--deterministic`), so the game runs at its own pace with live input.

## What to check

1. **New Game to the end.** Play the story from New Game: the garage tutorial (Corn, then Gum and the right trigger),
   Dogenzaka Hill and every chapter after it, to the ending. Note where each session starts and ends.
2. **Saving and loading.** Save at the game's own save points (the pause map's SAVE when it is offered) and load in a
   later session (the title's Load Game). The save must carry the progress: chapter, characters, graffiti.
3. **Change characters.** From the pause map at the garage, once it is offered, change characters a few times. The M8
   survey (§5) saw a crash in `FUN_0006C360` after a character change in a state only a poke could make; this checks
   the real one.
4. **What the picture shows.** Anything drawn wrong, and especially:
   - textures that look stretched or a single colour where a stage reads a second UV set (the `fixed-function texgen`
     warning);
   - geometry that looks too bright (the `fixed-function lighting ... drawn unlit` warning);
   - any magenta texture (an unconverted format: the log's `TextureCache` warning names its code);
   - render-to-texture screens (the character select's portrait and anything like it).
5. **Sound and input.** Music and effects as expected (the M6 hand check covers the first listen); controls respond.
6. **Stalls, traps and crashes.** A stall writes `stall: no frame presented for 15 s ...` and a minidump; a trap stops
   the game with exit code 0x7A and a `TRAP` line; a crash writes `CRASH ...` and `jsrf-crash.dmp`. Keep the log and
   the dump of each.

## How to record a session

Add a section `## Session <date>` with: the build (commit), where play started and ended, every save and load, and
each problem with its log lines (the `TRAP`, `CRASH`, `stall` or warning text) and what was on screen. Never commit
the logs, dumps, saves or screenshots: they hold game data (AGENTS rule 3); describe what they show instead.
