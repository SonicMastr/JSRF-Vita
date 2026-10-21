# M20: the full decompilation, hot paths first, and the end of the bridges (the user's goal of 2026-10-21)

## Why

The user's goal: "a full decompilation and optimization for Neon to fill in the rest of the gaps and essentially get rid
of the bridges."

On the PS Vita the game thread limits the title flyover at about 40 ms a frame (spec M18-D4.18). One Razor capture of
the heavy window (p31cpu, 2026-10-20, 39.26 ms a frame by the thread census) splits it by kind of code:

| Code | ms a frame |
|---|---|
| Translated game code (`generated::f_*`) | 12.9 |
| Bridges: `run_adapter`, the typed game rows, the indirect-call lookup | 3.4 |
| Decompiled rows and the translation's runtime helpers | 6.5 |
| Native hot paths (spec M16, M18-D8) | 3.6 |
| The D3D front | 9.1 |
| Library (`memcmp`, `__udivsi3`, `__udivmoddi4`, ...) | 2.8 |

A bridge exists only where translated code and host or decompiled code meet: the guest stack residue the hybrid host
leaves must be reproduced there (spec M14-D10), because the game reads stack it never wrote. A call from decompiled
code to decompiled code is a C++ call and has no bridge. So decompiling the callers removes the bridges, and the
translated time with them.

The translated time is concentrated: 608 translated functions are sampled on the game thread; the hottest 100 hold 82%
of their samples, 200 hold 93%, 400 hold 99%. Of the 200 hottest, 43 (24% of the time) are closable now, 52 (34%) are
blocked only by a virtual call, 42 (12%) by a game function not yet decompiled, 14 (6%) by an XDK function, and the rest
transitively (`tools/decomp_frontier.py --blockers`, 2026-10-21). Expected result, from an assumed 1.5-2.5x for native
over translated code on this memory-bound thread: 8-14 ms off the game thread, before the NEON work.

## M20-D1 Scope and order

- Everything is decompiled in the end: the 6,036 game functions without a row (of 6,334). Order is by measured cost:
  1. the game thread's hot set, the functions sampled on it in the title's heavy window and the Dogenzaka stage, in
     bottom-up layers, the hottest layer first;
  2. the other threads' game code (CRI's glue is library code, spec M11-D5, and stays out);
  3. the rest by `tools/decomp_frontier.py --layers`.
- Each function follows AGENTS "Decompiling game code" unchanged: Ghidra reading, portable C++17, bit-exact floating
  point (M9-D6, M10), unit tests on hand-worked values, its row, A/B and the hash compare. Nothing here relaxes
  exactness; the NEON work (D5) is exact or it is not kept.

## M20-D2 Guest calls from portable code (the registry M9-D4 deferred)

A virtual call, a callback or a call to a function not yet decompiled goes through one portable service,
`game/include/game/guest.h`:

- `game::guest::Call` names the target (a guest address), the convention (cdecl, stdcall, fastcall, thiscall), ECX and
  EDX, the stack argument dwords, and the result kind (EAX, EDX:EAX, or ST0 as a double). `game::guest::call(const
  Call&)` returns EAX, EDX and ST0. `game::guest::virtual_target(self, slot)` reads `[[self] + slot]`, as the original's
  `MOV reg,[ECX]; CALL [reg+slot]` does, before anything is pushed.
- The hosts install it, as they install `game::kernel` (M11-D2):
  - **jsrf-native** first looks the target up in the registry of decompiled rows: each `JSRF_ROW` also registers a
    direct caller for its function and call shape (the dword arguments unpacked into its typed parameters, no guest
    stack touched). When the row selected at that address is that function and the call's shape matches, the row
    runs directly: no bridge. Otherwise the call runs on the thread's `Cpu` (`native::thread_cpu()`): the arguments
    and `xkrnl::kGuestCallReturnAddress` pushed on the guest stack, ECX and EDX set, the target's slot called (an XDK
    function's adapter through `call_external`), ESP put back as the convention leaves it.
  - **the hybrid host** calls the original, or the replacement registered there, through `xkrnl::call_guest_regs`.
  - **tests** install a fake that records the calls and returns scripted results.
- A decompiled function that calls through the registry writes nothing to the guest stack where the original pushed
  its arguments; only the translated path pushes them, below the bridge's block. Runs are compared with
  `--stack-scrub` as for every row (M11-D8).
- *(Found 2026-10-21, wave 1's merge.)* So a callee that reads stack bytes it never wrote sees other bytes when its
  caller is decompiled. `stage::acquire_slot` (0x0006EA90) calls the render wrapper's slot +0x40, which copies a
  part-filled buffer of its stack into the heap: with the row on, `integration_diff` diverged at frame 16 in the heap.
  A function whose guest callee reads stale stack keeps its translation until that callee is decompiled too; the
  bisection of `integration_diff`'s replacements finds such rows.
- `tools/decomp_frontier.py`: a `vcall` or `indirect` call no longer blocks; the function's README names the call and
  its target set.

## M20-D3 XDK calls from portable code

*(Amended 2026-10-21, before any batch: one registry instead of a second, typed table.)* Decompiled code calls the XDK
functions the game calls (D3D8, DSOUND, XAPI's XPP, XGRAPHC) through the guest-call registry of D2, by the function's
address in `symbols/xdk.csv`, as it calls game functions. Each replacement row (`xkrnl::xdk_row`) carries a word
invoker (`xkrnl::word_invoker<F, C>`) beside its adapter, and `jsrf-native`'s boot registers every installed
replacement with what its slot then holds: a call with the row's convention and stack dwords is a C++ call of the
replacement, with no adapter and no guest frame. The hybrid host's `call_guest_regs` reaches the replacement through the
original's patched entry. `tools/decomp_frontier.py` counts a replaced XDK function (an `xdk_row` in
`libs/<library>/src`) as portable; an XDK function that no library replaces is still a blocker, as before.

A decompiled row that makes a D3D or DirectSound call has an effect outside guest memory that A/B would make twice, so
it is lockstep-only (spec M11-D3) and is checked by the hash compare.

## M20-D4 CRT helpers the translation calls

The CRT's `floor` (0x0017C61D), `ceil` (0x0017C54F), `_controlfp`'s helpers (`__ctrlfp` 0x0017F03A, 0x0017EED5) and the
other helpers the profile names run translated today (about 0.2 ms a frame together in the heavy window: 87 of
the game thread's 17,478 samples a frame). Each gets a
native override with the original's exact results, x87 status and control word, and guest stack effects, tested against
the translation, before the batches start.

## M20-D5 ARM and NEON work

Applied to decompiled code only where it stays exact and is measured on the device (M18 pass rule 3):

- packed SSE through `Float4` on NEON lanes (`game/include/game/float4.h`), and the fast paths of spec M18-D8 for add,
  subtract and multiply expressions;
- *(Dropped 2026-10-21.)* The translator's division already divides in 32 bits when EDX is 0 (`div32`,
  `game/include/game/recomp/ops.h`, since M13). The profile's `__udivsi3` and `__udivmoddi4` samples (0.7 ms a frame
  together) are mostly host code's on other threads, the mixer's `render_voice`, rhi's texture and statistics code, SDL:
  the ranking script counts every library function as the game thread's;
- prefetch in the hot traversals (the collision gather, the task and model walks), as M18 did;
- data structures stay the game's (guest memory layout is the contract); only host-side scratch may change shape.

## M20-D6 How the work is done

- Each batch is one bottom-up layer of the hot set within one area (`game/src/<area>`), or a few small areas, and runs as
  an `sdd-implementer` subagent in its own git worktree with a written brief (AGENTS M12-D10: the junctions, the
  shared lists the main session resolves). Up to four batches run at once. The main session writes the briefs, merges,
  runs every-call A/B and the hash compare on the merged result, and builds for the device.
- The registry (D2), the XDK table (D3) and the CRT overrides (D4) are done inline in the main session first: every
  batch depends on them.
- After each merged layer: a device run of the title's heavy window with a Razor capture (spec M18-D1's harness),
  reporting the game thread's translated and bridge ms and the census.

## M20-D7 Done

- The game thread's translated and bridge samples in the title's heavy window are under 0.5 ms a frame together.
- `tools/decomp_progress.py` reports every game function decompiled.
- The integration tests (`integration_diff`, `integration_native`, `integration_lockstep`) pass with every row, and the
  device runs fast_route213 and `dogenzaka_stage` to the end with probes equal to the translated build's.

## Device results (title heavy window 1171-1441, Razor CPU capture)

- **Wave 1 as merged** (858bce43; the objects, render, stage and model areas, 157 rows), p39 against p31 in one
  session: the game thread 39.62 -> 44.19 ms a frame. Three costs, not the decompiled code: the registry's dispatch
  through the service on every call (about 3.2 ms), the thread's `Cpu` through a C++ `thread_local`, which the Vita
  emulates (`__emutls_get_address`, about 1 ms), and `objects::draw_members`' row taking the native billboard group's
  slot (spec M18-D8). Fixed in f7b9e595 (D2's resolved calls, `thread_cpu_fast`, the row dropped) and 63a849ff (the
  exit line's counters without an atomic add).
- **Wave 1 with the fixes** (63a849ff), ABA in one session (p31, p41, p31): the game thread 40.80 / **41.07** / 40.86 ms a
  frame, fps 23.98 / **22.85** / 23.86. The game thread's work is level with the translation's (+0.24 ms, within the
  run-to-run spread); the frame rate is 1.1 fps lower in both comparisons, with the game thread idle about 2.5 ms more a
  frame, a cause not found yet. Where the decompiled code replaced translations one for one it is no faster at -O3
  (`draw::draw_record` 0.63 ms a frame plus its bridge 0.12, against 0.50 for the translation of 0x00159650): those
  functions are bound by their guest-memory loads, which the C++ makes as the translation does. A decompiled leaf
  called from translated code pays a bridge about its own size (`stage::find_value` 0.27 ms, its bridge 0.25 ms).
- So decompiling alone does not speed the Vita up; what can is the work D5 names (layout, NEON, removing the guest
  loads) on code already decompiled, and whole call chains rather than leaves below translated callers.

## Not in this milestone

- Changing what the game draws or computes; every row is exact.
- Replacing the D3D front's emulation with a native renderer path (MH3's deferred model preparation): it becomes
  possible once the render library (the device wrapper at `[0x00251D6C]`, the material record) is decompiled, and
  is planned then.
