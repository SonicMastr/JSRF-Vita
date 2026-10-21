# M20 implementation plan: the full decompilation, hot paths first

Spec: `docs/superpowers/specs/2026-10-21-m20-full-decompilation-design.md`. Work happens in the `front-cost` worktree
(`C:/Users/jaylo/jsrf-wt/front-cost`, branch `claude/wt-front-cost`), pushed to `main` as a fast-forward.

## Done

- **T1 (M20-D2) the guest-call registry.** `game::guest` in the core, `native::install_guest_service` on `jsrf-native`
  (direct word-invoker calls of selected rows, the translation otherwise), `game::hybrid::install_guest_services` on the
  hybrid host, `decomp_frontier.py` no longer blocking on virtual or indirect calls. Commit 20aa9b8b.
- **T2 (M20-D3) XDK calls through the registry.** `xkrnl::word_invoker`, `XdkReplacement::direct`, the boot registering
  every installed XDK replacement; the frontier counts the 156 replaced XDK functions as portable. Commit 0e25ff7d.
- **T3 the pilot row.** `draw::draw_record`, 0x00159650 (the hottest translated function of the title's game thread):
  seven virtual calls through the registry, lockstep-only.

## The hot set

`decomp_frontier.py` with T1 and T2 makes 173 of the 400 hottest translated functions of the title's game thread
closable (50.7% of their samples, p31cpu, 2026-10-21). By area window (functions with a native body or a row left
out):

| Batch | Window | Functions | Bytes | Share of translated samples |
|---|---|---|---|---|
| B1 render library A | 0x0014D000-0x00154000 | 24 | 2,680 | 4.5% |
| B2 render library B | 0x00154000-0x0015A000 | 14 | 1,830 | 5.4% |
| B3 render library C | 0x0015A000-0x0016C000 | 17 | 3,518 | 3.6% |
| B4 stage draw | 0x00066000-0x00070000 | 19 | 5,521 | 6.5% |
| B5 model data | 0x0005B000-0x00062000 | 15 | 6,234 | 7.5% |
| B6 objects | 0x0007B000-0x000C4000 | 33 | 4,837 | 9.5% |
| B7 core | 0x00011000-0x0001E000 | 19 | 4,156 | 4.7% |
| B8 traversal | 0x00024000-0x0004F000 | 15 | 2,650 | 2.4% |
| B9 misc | 0x00118000-0x0014D000 | 13 | 1,203 | 1.5% |

A batch takes every closable function of its window, not only the hot ones: the cold ones are part of the full
decompilation and often callers' blockers. After each wave the frontier is computed again; the next wave's batches come
from the new closable set.

## Waves

- **Wave 1:** B4, B5, B6, B2 (the four largest shares), four batches at once.
- **Merge and check** (main session): the shared lists, both presets' builds and unit tests, every-call A/B of the
  wave's A/B-able rows, `integration_diff` and `integration_native` with `JSRF_XBE` set, the portable check, the Vita
  build, then a device run of the title's heavy window with a Razor capture: the game thread's translated and bridge
  ms against p31cpu. Push.
- **Wave 2:** B1, B3, B7, B8; then B9 and the new frontier's batches, until the game thread's hot set is done.
- **The rest:** the frontier's layers over the whole game, in area batches, until `decomp_progress.py` reports every
  game function.
- **NEON (M20-D5):** in each batch where it applies, and a pass over the decompiled hot set at the end; each change
  kept only by a measured device gain.

## The batch brief

Each batch is an `sdd-implementer` subagent in its own worktree (`make_batch_worktree.sh <name>` in the session's
scratchpad: a worktree of front-cost's HEAD with the submodules junctioned to `C:/Users/jaylo/jsrf-wt/_external`;
removed only with `remove_batch_worktree.sh`, which unlinks the junctions first). Its brief gives:

1. The window, its closable functions in layer order (`tools/decomp_frontier.py --window <lo>-<hi> --strict --layers`),
   and the hot ones with their share.
2. AGENTS.md "Decompiling game code", unchanged, with these M20 points:
   - virtual, indirect and not-yet-decompiled calls go through `game::guest` (`virtual_target`, then `thiscall`,
     `call_stdcall`, `call_cdecl`, `call_fastcall` or `call` with the original's convention and result kind); XDK
     calls the same way, by the function's `symbols/xdk.csv` address;
   - the reads around each such call keep the original's order: a field the original reads after a call is read after
     the guest call, and a vtable is read again for each call (`virtual_target` each time);
   - a row whose calls reach D3D or DirectSound (directly or through the render library's virtual methods) is
     lockstep-only, with that reason; its unit tests use a fake `game::guest` service that records the calls (see
     `tests/game/test_draw_record.cpp`);
   - the area's own files only: a new area gets its list, table, `rows.h` and `kAreas` lines, its
     `game_overrides.cpp` include and its count in both table tests, which the main session merges.
3. Checks before its report: both presets build warning-free (`scripts/build.ps1` or the session's `fcbuild.ps1`), the
   unit tests pass on both, and every A/B-able row passes `--ab <names> --ab-every 1` in a deterministic run of
   `tests/integration/inputs/fast_route213.txt` from a warm snapshot (the A/B line lists comparisons for each, or the
   README names the unit tests that cover a row no script reaches).
4. One commit per layer in its worktree, with the trailers; no push. Its report lists the rows, their shapes, the
   lockstep-only ones and why, anything not done and its blocker.

The worktree rules of AGENTS M12-D10 hold: junctions to the shared copy only, `git -c diff.ignoreSubmodules=all`, no
`rm -rf` on variable paths, no `git worktree remove --force` on a worktree with junctions.
