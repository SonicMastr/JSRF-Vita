# M8: Playable on Windows — Design

- **Date:** 2026-10-06
- **Status:** Accepted for implementation. The controller took the decisions under the user's standing instruction to finish the project autonomously. The work runs inline (AGENTS "How work is organised").
- **Parent spec:** the umbrella `2026-10-01-jsrf-decomp-architecture-design.md`, milestone M8 (§11): *the game can be finished start to end on the hybrid host, and a save written by one run loads in another.*
- **Starting point:** M7 is merged. The survey `docs/superpowers/notes/2026-10-06-m8-survey.md` found:
  - how the pause screen unlocks saving;
  - that saving and loading through the game's own screens work on the host;
  - that gameplay as far as the character select has no trap, but draws to an off-screen render target are skipped, so the character select shows a magenta portrait;
  - one unexplained stall at the title (`docs/superpowers/notes/2026-10-06-title-stall.md`).

## 1. Goal and exit criteria

**Goal.** The game can be played from New Game on the hybrid host, saves and loads, and draws what gameplay draws. What a script cannot show is checked by a person.

**Exit criteria.**
1. **Save round trip** (`integration_save`, deterministic, from a warm snapshot).
   - Run A plays `tests/integration/inputs/save_game.txt`, with saving unlocked by `--poke *0x0022FCE0+0x7F34=0x80000001@4700` (M8-D2), and saves through the pause map's SAVE entry. Afterwards `U:\99271B32E8BB\JSRFDATA.SAV` (41,088 bytes) and `SaveMeta.xbx` exist in its userdata.
   - Run B starts from run A's userdata, plays `tests/integration/inputs/load_game.txt`, and loads the save from the title's Load Game. Its log shows `Media\Mission\mssn0197.bin` opened after the load (a New Game never opens it).
   - Neither run traps or crashes; both end by `--run-for`.
2. **Render-to-texture** (M8-D3). Run B's character select draws its portrait:
   - after the load, no `d3d: draws` line reports a skipped draw except reason `range`;
   - there is no `TextureCache layout` warning for format code 0x11.
   - Unit tests cover the rhi pass targets, the validator, the null backend, and xd3d8's target and texture aliasing. A GPU test renders into a target and samples it.
3. **Stall watchdog** (M8-D4).
   - In normal mode, a stretch of 15 s with no presented frame logs `stall: no frame presented for 15 s` and writes a minidump with every thread's stack, once per stall.
   - Its decision logic is unit-tested.
4. **Gameplay sweep.** The scripted flows of criteria 1 and 2, and New Game into the garage, show no trap and no warning that is not triaged in the M8 notes (fixed, or described with its effect).
5. **A person's playthrough** (M8-D1). `docs/superpowers/notes/2026-10-06-m8-hand-check.md` lists what a person checks:
   - New Game to the end of the game on the hybrid host, with a controller;
   - saving at the game's own save points, and loading in a later session;
   - what to record and where.

   The criterion is met when the list exists and the automated criteria pass. The playthrough itself is recorded as pending until a person reports it, as the M4a and M6 hand checks are.
6. **Builds and docs.** All presets build warning-free and every test passes. README (status, `--poke`'s pointer form, the stall line, `integration_save`), AGENTS (rendering rules for targets) and the umbrella status are updated.

## 2. Decisions

| # | Decision | Rationale |
|---|---|---|
| M8-D1 | **The umbrella's "finished start to end" is a person's check.** M8's automated part covers what the host owns: saving and loading, rendering what gameplay draws, and catching stalls. A scripted playthrough reaches the garage talk and the pause screens. The tutorial and the stages need steering in 3D, which a script can do only with many blind iterations (survey §2). | The host's correctness does not depend on how far a script gets. The game logic that decides where the story allows saving runs natively and unchanged. |
| M8-D2 | **The save is unlocked by a deterministic poke through the game object's pointer**: `--poke *<pointer>+<offset>=<dword>@<frame>` reads the pointer (inside the XBE) at that frame and writes behind it, only into committed guest memory. Variable 0x1B3 = 0x80000001 turns on the save entry exactly as the story's save points do (survey §1). | The rest of the save path (the slot scan, `XCreateSaveGame`, the file writes, the load and its checks) is the game's own and runs unchanged. A developer option keeps it out of normal play. |
| M8-D3 | **Render-to-texture.** <ul><li>An rhi pass draws to the back buffer or to a target: a color texture and, optionally, a depth texture, both created as targets.</li><li>Textures gain a usage (sampled, color target, depth target) and a `D24S8` format.</li><li>A viewport is in pixels of its pass's target.</li><li>In xd3d8, `SetRenderTarget` with a surface other than the back buffer ends the current pass and begins one on that surface's target, created on first use and keyed by the surface's memory. Its depth surface gets its own depth target. Every off-screen color target is RGBA8.</li><li>Clears and draws go to the bound target, and draws convert to clip space with its width and height.</li><li>A texture whose memory is a target's (the Xbox shares it: the character select's target is level 0 of the texture it samples) binds that target, with no conversion or upload.</li><li>CPU reads of a target's memory see the guest bytes, not what the GPU drew. The game does not read them back (no Lock of the target surface in the survey), and it is a stated limit.</li></ul> | The NV2A renders to any surface and samples the same memory. Mirroring that by memory address needs no knowledge of the game. RGBA8 targets hold every 16- and 32-bit color format the game renders. |
| M8-D4 | **A normal-mode stall watchdog.** <ul><li>A host thread wakes every second and compares the presented-frame count.</li><li>After 15 s with no new frame (the game presents during loads) it logs one Error line and writes `jsrf-stall-<n>.dmp` next to the log, with every thread's stack.</li><li>It re-arms when frames resume.</li><li>Deterministic mode keeps the run token's own watchdog (M4b), so this one is off there.</li></ul> | The title stall left no evidence. The crash filter already writes minidumps (spec §6.5); a stall needs the same, taken while the threads are still stuck. |
| M8-D5 | **Scripts stay button timings.** `save_game.txt` and `load_game.txt` extend `new_game.txt`'s timings, and their comments describe each press (survey §3). Menus need a press after the menu has settled, held for fewer than 15 polls. | M4a-D4 and the M4c findings. |

## 3. Execution order

1. The pointer form of `--poke`, with unit tests. Already written during the survey.
2. `save_game.txt`, `load_game.txt` and `integration_save` (criterion 1).
3. The stall watchdog (criterion 3).
4. rhi pass targets: the frame list, the validator, the null backend, and the SDL GPU backend with a GPU test.
5. xd3d8 targets and texture aliasing, with unit tests. The character-select check in `integration_save` (criterion 2).
6. The gameplay sweep: triage the remaining warnings (criterion 4). Retest "change characters" after a real load (survey §5).
7. The hand-check note, docs, the full suite on both presets, then the final review.
