# M18: facts about the game thread, its couplings and the Vita's cores (2026-10-18)

The facts the M18 spec (`docs/superpowers/specs/2026-10-18-m18-game-thread-design.md`) rests on, condensed from four
read-only reader reports of 2026-10-17 that stay outside the repository (section 11), plus a few checks made on
2026-10-18 (marked so). Addresses are in the user's XBE (base `0x00010000`); `game` is `*(0x0022FCE0)`. This note holds
addresses, names, counts and timings only, no game code (AGENTS rule 3). "Estimate" or "unmeasured" marks every number
no device run produced directly.

Paths are relative to the repository root; `notes/` is `docs/superpowers/notes/`, `specs/` is `docs/superpowers/specs/`.

## 1. The frame

One fixed 1/60 logic tick per presented frame; nothing elapsed-time-driven (`notes/2026-10-16-m16-full-speed-facts.md:3-16`).
The main loop `0x00013F80` calls `0x00013A80(game)` forever. One turn:

| Phase | Range | What runs |
|---|---|---|
| PRE | `0x00013A80`..`0x00013B1F` | `0x00065C80` clears the 4×64-byte table `0x00251DF0`; viewport-mode flags `game+0x40..+0x4C`; input through `0x000659C0` and `0x0005F590` (writes `0x00251DE4..`); `game+0x74 = 0` at `0x00013B1C`; one `malloc` and one `free` a tick, two critical-section pairs |
| UPD | `0x000123E0` | QueryPerformanceCounter at `0x000123EB`; subsystem pre-updates; the early task pass `0x00011070`; `0x0001D920` (collision); the late pass `0x00011D00`, which destroys killed subtrees; QPC at `0x00012551`; `0x0006E910` |
| MID | pacing mode 0 only (`game+0x94 == 0`, `0x00013B2C`) | the draw-tick hook site: `0x0015FA20` (`RDTSC; RET`) called at `0x00013B33`; colour packing `0x000694A0` ×12; `D3DDevice_SetGammaRamp` once a tick (`0x00152210`) |
| DRAW | `0x00013930`, called at `0x00013D79` | QPC at `0x0001393C`; device-wrapper calls (SetRenderTarget, Clear, SetTexture ×4, slot 0x14C ×4; `0x0001394B`-`0x00013A1E`); the `game+0x74` test at `0x00013A24`; the scene traversal `0x000131F0` at `0x00013A2D`; QPC at `0x00013A46` |
| POST | | debug overlay when `game+0x18`; Present through wrapper slot 0xB8 (`0x0014D090` → `D3DDevice_Swap` `0x00198F10`) unless `game+0x74` (skipped at `0x00013F1C`) |
| end | `0x00013F5C`-`0x00013F70` | `game+0x87E0` and `game+0x87E4` incremented (after Present's call at `0x00013F56`) |

Checked 2026-10-18 by disassembly: `0x000123E0` reaches its QPC call at `0x000123EB` through five instructions with no
branch (`sub esp, 0x10; push esi; lea eax, [esp+0xc]; push eax; mov esi, ecx`), so it is the update's first host entry
on every tick.

- `game+0x74`: "no scene draw and no Present this tick". Set by catch-up and `--skip-draw-every` at the draw-tick hook,
  and by the update itself at `0x0004D880` and `0x00051FC0` (event transitions; `host_common/pacing/draw_tick.h:16-21`).
  With it set the draw still makes its wrapper calls (`0x0001394B`-`0x00013A1E`) before its test at `0x00013A24`.
- Device wrapper `*(0x00251D6C)`, vtable `0x001E0F00`: slot 0xA8 `0x0014D340` SetRenderTarget, 0x60 `0x0014D020` clear
  colour `0x00264C14`, 0x64 `0x0014D030` Clear, 0x144 `0x0014FDE0` SetTexture, 0xB0/0xB4 `0x0014D080`
  (`xor eax,eax; ret 4`: BeginScene and EndScene are no-ops), 0xB8 `0x0014D090` Present.
- The traversal `0x000131F0` makes four passes over the list `game+0x7F9C` (linked through task +0x34); per object a
  matrix push `0x001BA9C0`, multiply by obj+0x18 `0x001BAAA0`, the draw slot, and a pop `0x001BAA50`; the matrix stack's
  top is reset before every task at `0x0001324A`.
- Dynamic vertex-buffer fills are bracketed by XAPI's `VirtualProtect` `0x00145A99` (→ `NtProtectVirtualMemory`), called
  by `0x00159330`, `0x00159140`, `0x001591C0`, `0x00159C90`, `0x00159D00`, `0x0015C730`. Two of them are separate open
  and close methods (vtable `0x001E1668`/`0x001E166C`): `0x00159C90` sets PAGE_READWRITE and returns the pointer to its
  caller, `0x00159D00` restores PAGE_READONLY. The writes happen in the callers while the bracket is open.

What the windows show. In deterministic PC runs of `tests/integration/inputs/fast_route213.txt` the A presses (polls
1700-2180) stop at Corn's line, and hybrid probes of frames 1700-3200 all show the garage talk: "gameplay"
(1681-2941) is the garage talk, the player never under control. The device's landing in that window is unverified,
because its loading ticks differ. A private route, `route_m18.txt` (fast_route213, then A every 60 polls to 3400, then
the left stick forward with alternating turns and A every 120 polls, to poll 9020), reaches garage free roam by tick
3800 and by tick 5300 the garage's passage signposted for Rokkaku-dai Heights (hybrid-host probes). That passage is an
exit a new game cannot take (the area opens in Chapter 2), so the window named "stage" below is the garage, the player
pushing into the passage's end wall, not a stage (corrected 2026-10-18; the first stage a new game reaches is Dogenzaka
Hill, `tests/integration/inputs/dogenzaka_stage.txt`, `notes/2026-10-18-recomp-table-coverage.md`). Its trace windows, in
calls of `0x00013A80`:

| Window | Ticks | Scene |
|---|---|---|
| title | 1300-1600 | the title-screen city flyover (the device's "heavy" window) |
| talk | 2000-2400 | the garage talk ("gameplay" in PC runs) |
| garage | 3800-4600 | garage free roam: skating, grinds, tricks, particles |
| stage | 5300-6300 | the garage: the closed Rokkaku-dai Heights passage, the player pushing into its end wall |

## 2. Sizes and guest accesses

| Measure | Value |
|---|---|
| Static direct-call closure of the draw `0x00013930` | 35 functions, 6,842 B, 114 virtual-call sites |
| Same for the update `0x000123E0` | 130 functions, 22,304 B, 26 virtual-call sites |
| Functions entered on the draw side, garage window | 339 functions, 78,262 B; 109 are vtable entries, most in the render library `0x0014C000`-`0x0015C000` |
| Functions entered on the update side, garage window | 599 functions, 189,033 B |
| Functions entered on both sides | 62-85 (matrix library `0x001BA8A0`-`0x001BB9C0`, math `0x0014C2D0`-`0x0014CDB0`, CRT float helpers) |

Guest accesses a tick (medians, translated code only; xd3d8's host work not counted):

| Window | Update reads / writes | Draw reads / writes | Distinct words the update writes / the draw reads / the draw writes |
|---|---:|---:|---:|
| title | 358k / 192k | 408k / 264k | 17,261 / 21,433 / 11,079 |
| talk | 179k / 71k | 108k / 68k | 5,754 / 5,298 / 6,080 |
| garage | 169k / 75k | 147k / 84k | 8,422 / 6,591 / 7,235 |
| stage | 159k / 72k | 211k / 135k | 9,647 / 8,540 / 7,253 |

## 3. Direct3D and kernel calls a tick (the trace)

From the trace reports' top draw-side call lists (`rep_<window>.txt`, section 11). The lists are truncated, so the
D3D totals are lower bounds. Counted 2026-10-18.

| Window | Ticks | D3D calls a tick (at least) | DrawIndexedVertices | SetVertexShaderConstant | NtProtectVirtualMemory in the draw | `malloc` in the draw (window) |
|---|---:|---:|---:|---:|---:|---:|
| title | 301 | 4,717 | 564.5 | 1,502 | 4.29 (1,292) | 8 |
| talk | 401 | 853 | 75.5 | 285 | 0 | 0 |
| garage | 801 | 861 | 80.6 | 247 | 0.69 (552) | 12 |
| stage | 1,001 | 2,219 | 212.4 | 736 | 0 | 0 |

- Draw-side D3D entries: SetVertexShaderConstant, SetTexture, SetTransform, SetStreamSource, SetIndices,
  DrawIndexedVertices, SetVertexShader, SetPixelShader(+Constant), SetRenderState_*, SetTextureState_TexCoordIndex,
  SetViewport, SetMaterial, SetLight/LightEnable, Begin/End/SetVertexData*, DrawVertices, D3DVertexBuffer_Lock, Clear,
  SetRenderTarget, SetRenderState_FogColor, and Swap in POST. QPC twice a tick in the draw, plus once every 120 frames.
- Update-side D3D: SetRenderState_FogColor (once a tick in the garage), CreateVertexBuffer, D3DVertexBuffer_Lock,
  D3DResource_Release (rare), and the inlined render-state writer `0x00150970`, which ORs `0x2000` into the D3D dirty word
  `0x0019DED8` and writes `0x0019E22C..0x0019E238`. MID: SetGammaRamp once a tick.
- Other guest threads (CRI's, slots 2-4; DSOUND): `ObReferenceObjectByHandle`, `KeSetBasePriorityThread`,
  `NtSuspendThread`/`NtResumeThread` (CRI's server loop), `NtReadFile`, `D3DDevice_BlockUntilVerticalBlank` (2 a tick,
  never on the game thread), `IDirectSoundBuffer_Lock`/`Unlock`/`GetCurrentPosition`.
- The draw's only allocations are `malloc(0x14)` and `malloc(12*n)` in `0x00013FF0` (trail records); the draw never
  frees. The update frees them (`sub_00014870` → `0x000147A0`).

## 4. Couplings between the draw and the next update

**What the draw reads that the next update writes (WAR).** 75-82% of the words the draw side reads are written by
nobody (models, materials, tables); 7-11% are state the update rewrites: about 1.4-6.3 KB a tick over 222-850 heap
runs per window. The draw reads 12-16 times more distinct words a tick than the next update overwrites. Writers and
readers: object pose and matrices (`0x00080BD0` → `0x00082770`/`0x00081860`), particles (`0x00062F50` → `0x00064E30`),
trails (`sub_00014870` → `sub_00014720`), task and list links, the matrix stack top `0x00264C10`, `game+0x74`.

**What the draw writes that the next update reads (feedback, RAW).** Ticks fired out of title 301, talk 401, garage
801, stage 1,001:

| # | Draw-side writer | Update-side reader | What | Fires |
|---|---|---|---|---|
| 1 | `0x0003E3C0` steps RNG2 `0x00251F28` (`0x00066950`) every third call per phased object (vtable `0x001CA490`) | 13 update sites; 16 functions reference `0x00251F28` | draw-order random sequence | title 141, garage 47 |
| 2 | `0x0005FE80` from the emitter draw `0x00064E30` increments +0x15C | `0x00062F50` returns early while it is 0 (`0x00062FE3`) and clears it (`0x00063746`) | particle spawn gating | 230-300 per emitter |
| 3 | `0x00013FF0` and `0x001BAB20` write per-object, per-view position rings | `sub_00014870` advances them, `0x000147A0` frees | trails | title 122, garage 183 |
| 4 | `0x00045DC0` stores a look-at matrix at this+0xF8 | `0x000465B0` loads it | a view matrix | every tick in talk, garage, stage |
| 5 | `0x0006A710` writes +0xC44 | `0x0006A770` (in `0x00074C70`) | variant or LOD choice | every tick |
| 6 | `0x000AE560` | `sub_000AE290` | 1-2 words of one object | every tick |
| 7 | `0x0014FDB0` ORs 0x1000 into the dirty word `0x0019DED8` | `0x00150970` read-modify-writes it | D3D shadow words | every tick in talk, garage, stage |
| 8 | `sub_00153FE0` | `sub_001540F0`, `sub_00154110` | render-library state | garage, 3 ticks |
| 9 | matrix pop `0x001BAA50` leaves the top `0x00264C10` | `0x001BA8A0` at the update's first use | one global matrix stack | every tick |
| 10 | `0x001497DC` (in #3's `malloc`) | later `malloc`/`free` | heap metadata | when #3 allocates |
| 11-12 | title only: `0x000C29C0`, `0x000BDFD0`, `sub_000B2D20`, `0x000B06E0`, `0x0006A970` | title objects, global `0x0020C6C8` | | every tick |

So five paths fire every tick in the gameplay-like windows (#4, #5, #6, #7, #9). Removing the draw changes later logic
(RNG2, particles, heap layout diverge from tick 2,304; `notes/2026-10-16-m16-full-speed-facts.md:101-169`).

**Scratch both sides write (WAW).** The matrix stack `0x00264C04` → `0x00264C10` and its cells (40 MMATRIX functions
`0x001BA8A0`-`0x001BB9C0`, the only code that references `0x00264C04`); `0x00231D40..0x002322E0` (1,440 B, the output of
`0x001BABA0`, an immediate in 17 functions on both sides); `0x00264BB4` (the math library's x87 round-trip global, 17
functions); `0x00264BD8` (`0x001BAC70`'s scratch); per-object matrix palettes (640-960 words per window); `0x0019DED8`
and other shadow words; heap metadata.

**Draw-private writes** are 73-87% of the draw side's non-stack writes: wrapper and render-library caches
(`0x001FA1CC`, `0x001FA1D0`, `0x00251D40..0x00251D88`, `0x001F93C8`, `0x0022E5C0`, the texture transforms
`0x0022E9C0..`, the view matrices `0x00264C60..`, the fps meter `0x00264FF8`), draw lists and sort keys
(`game+0x7FAC/+0x7FB0`, `+0x87EC..+0x87F8`, task +0x14 and +0x40), and the dynamic vertex buffers `0x00159330` fills.
They make object draws order-dependent among themselves.

**Other threads.** Over all four windows no non-stack word was touched both by the draw side and by another guest
thread. The only cross-thread data edge is update → CRI (`0x0027B25C`, `0x0027B300`, `0x0027B3A4`, `0x0027B448`, written
by `0x0013EB30`, read by `0x0013E9E0`). The tracer cannot see host code: xd3d8's reads of vertex and texture bytes are
outside it, and the four windows exclude the intro and loading.

**Update children.** The three big children form a chain both ways (garage: early pass → late pass 1,731 words, late →
early 1,829, `0x0001D920` → late 1,501). Cross-object reads a tick (words): update 240-1,038, draw 177-484. Neither
phase is a set of independent objects.

## 5. Costs on the device

**The gameplay game thread is about 20-21 ms a frame at 444 MHz, marker-free (derived).**

- M17's "29 ms" (`specs/2026-10-17-m17-native-gxm-renderer-design.md:51-53`, `:961`) was arithmetic: 35.8 ms scheduled
  with Razor scopes on the first 444 MHz build (before the dispatch page index and the M16-D11 Swap fix; local ledger
  `.superpowers/sdd/2026-10-15-m16-native-hierarchy/progress.md` L1255) minus 6.75 ms of scopes scaled from "about 9 ms
  at 333 MHz" (`notes/2026-10-16-m16-full-speed-facts.md:33-34`, no derivation recorded).
- A marker-free capture at 444 MHz (prod417 + pacing, vitaGL, 34.2 fps) measured the game thread running 753 ms of
  1,035 ms, about 21.5 ms a frame, plus about 7 ms a frame in `WaitSema` (ledger L1261; window not recorded).
- gxm zero-copy gameplay runs at 47.76 fps (20.94 ms) while the game thread limits the frame: the render thread idles
  about 2.4 ms a frame in fence waits and the game waits 0.2-0.23 ms a frame for recording storage
  (`notes/2026-10-17-m17-frame-prep-design.md:9-13`, `:1166`). That build was S6's scratch over the bring-up renderer
  (`notes/2026-10-17-m17-gxm-spikes.md:545`); K1 alone measured 44.88 fps (`:391`). K1 with D5a is unmeasured; D5a is
  not implemented at `a12967a` (no `arena_fence` in `libs/`, `kHeapBytes` still 64 MiB, `host_native/vita/budget.h:7`).

**Windows** (fast_route213, DevKit Size, `--catch-up 1`, 444/222/222/166 MHz, after a reboot; spikes note):

| Window | What it is | Draws a frame (mean, max) | Runs MiB | GLES2 fps | gxm K1 | gxm zero-copy (S6) | Limiter |
|---|---|---:|---:|---:|---:|---:|---|
| intro 121-1111 | movie and logos | 4.5, 512 | 4.93 peak | 59.5-59.9 | 59.48 | 59.42 | vblank |
| heavy 1171-1441 | title city flyover | 576.5, 605 | 5.17 | 10.00-10.11 | 9.91 | 10.34 | game thread |
| garage 1531-1621 | the talk's speech bubble | 79.2, 155 | 2.08 | 32.58-33.05 | 36.18 | 32.24 | not the render thread; game thread or GPU |
| gameplay 1681-2941 | garage hub, the talk | 71.9, 78 | 1.17 | 39.94-39.97 | 44.88 | 47.76 | game thread |

The heavy scene is not a loading screen (576.5 draws every frame for all 271 frames). Its game thread is about 97 ms a
frame (1000/10.34) against 42-58 ms on the render thread. M17's "about 294 draws a frame" (spec :34) predates the
census's 576.5.

**Two-point model at 444 MHz (estimate).** Gameplay (20.94 ms, 71.9 draws, about 1.17 MiB) and heavy (96.71 ms, 576.5
draws, 5.17 MiB) are both game-thread bound. With S6's uncached append cost of 3.23 ms/MiB,
`T = F + d × draws + 3.23 × MiB` gives d ≈ 123-125 µs a draw and F ≈ 8.2-8.9 ms a frame. It predicts about 25 ms for
the garage, about 33 ms for new_game's later windows (149 draws, 2.04 MiB) and about 63 ms for none.txt 2942-6000 (310
draws, 4.89 MiB). Taking the census's 13.7-16.7 KB of runs a draw, it predicts about 22-24 ms for garage free roam (81
draws) and about 40-46 ms for the "stage" window (212 draws; the garage passage above). Dogenzaka Hill, the real first
stage, logs 216.7 draws and 2.55 MiB a frame in ticks 24300-25300 of `dogenzaka_stage.txt` (PC scene signature,
jsrf-native, 2026-10-18), which the model puts at about 43-44 ms. All unmeasured on the device.

**The instrumented 333 MHz partition** (repeat398, vitaGL, scopes, garage entry; stale in four ways at once):
update children 9.42 ms, object callbacks outside draw entries 18.07 ms, draw entries (host xd3d8) 16.56 ms, of about
49 ms (`notes/2026-10-16-m16-whole-frame-costs.md:284-286`). Its shape (update about 20%, draw entries about 34%,
object callbacks about 37%) is the only split that exists; no millisecond of it converts to 444 MHz.

**xd3d8 on the game thread under `--renderer gxm`, per draw** (`libs/xd3d8/src/draw_recorder.cpp:263-341`):
`begin_draw_snapshot` compares the shadow bytes `0x0019DEE0..0x0019E327` (1,096 bytes; 68% reuse on the PC title run);
`index_range`, a min/max over every index; NV2A `IndexedVertices::compact` (a remap and gather); NV2A
`VertexDrawData::create_deferred` (`libs/rhi/src/vertex_payload.cpp:142-180`: a `shared_ptr` node and a constants vector,
two heap allocations, and a copy of every constant row; 244 NV2A draws a heavy frame, 18 in gameplay); the run's
`FrameList::append` or `allocate` + gather; pre-transformed (XYZRHW) conversion into a `std::vector<ClipVertex>` (4% of
fast_route213's draws); `submit`: index append, a texture-cache lookup per stage, and a dirty texture's unswizzle on this
thread. Estimated share in gameplay: about 4-6 ms, of which the appends are about 3.1-3.8 ms (estimate).

**Bus and memory costs** (S6, `notes/2026-10-17-m17-gxm-spikes.md:466-517`): `memcpy` run by run into `USER_RW` 4.96
ms/MiB, into `USER_RW_UNCACHE` 3.23 ms/MiB; NEON read of every word, no prefetch, 8.08 (cached) and 7.59 (uncached)
ms/MiB; with PLD 256 bytes ahead, 2.24 (cached) and 7.59 (uncached). A CPU0 pointer chase slows by 44% while CPU1 copies
into `USER_RW_UNCACHE` flat out (scattered read-modify-writes +62%, streaming +42%); CPU reads load the bus barely
(+0-1%); GPU reads of `USER_RW_UNCACHE` cost the chase +13% and streaming +44%. A copy from a source in no cache of the
copying core costs 9-13 ms/MiB, 4-6 with PLD, against 2.7 from a warm source (`:430-431`).

**Waits on the game thread.** Swap waits only for flip n-2 since M16-D11. Recording storage (FrameQueue acquire,
inside the draw phase: the recording is acquired at the first Clear, `libs/xd3d8/src/frame_builder.cpp:11-14`):
gameplay 0.2-0.23 ms a frame, heavy plus garage about 1.2 ms a frame (frame-prep note L1175). QPC four times a tick.
Unmeasured: critical sections, file I/O, guest heap calls.

**Runtime shares** (process-wide PC samples at 333 MHz, mostly before DirectMemory and the page index): 8,942 translated
functions, 4,978 `JSRF_RC_CALL_INDIRECT` and 208 `JSRF_RC_TAIL_INDIRECT` sites; `native::run_game_row` 3.4-4.8% of
samples; `call_indirect` 2.52% → 1.10% after the page index; translation text 9.8 MB at `-Os`, and `-O2` (12.5 MB) was
5.4% slower in one instrumented run (`notes/2026-10-16-m16-full-speed-facts.md:47-51`).

**Scopes' cost.** A clock read costs 0.71-0.74 µs on the device (`sceKernelGetProcessTimeWide`, spikes note :406-407).
Instrumented runs at 444 MHz measured 34.5-36.7 ms against 21.5 ms marker-free; no instrumented M16 number converts to
production milliseconds.

**Stale numbers** (do not design from them without a re-measure): every Razor attribution of M16 runs 296-400 (333 MHz,
vitaGL, scopes, garage entry, before DirectMemory, the page index, M16-D11 and FVL); "update about 9.6 ms" and "about 7
ms a tick at 444"; M17's "29 ms" and "about 294 draws"; the 21.5 ms capture (vitaGL, window unrecorded); "47.7 / 10.3 /
32-36 fps with zero-copy" (scratch, bring-up renderer); any run not after a reboot (the devkit's sticky 6% slow state,
`notes/2026-10-17-vita-devkit-measurement.md`).

**Catch-up arithmetic.** With a shown frame of S ms and an unpresented tick of U ms (the update plus the draw's
non-scene part, 4-8.5 ms, estimate), `--catch-up 3` keeps full game speed when S ≤ 16.68 + 2 × (16.68 − U), that is
S ≤ 34-38 ms for U = 6-8 ms; otherwise it runs 3 ticks per S + 2U ms.

## 6. Native hot paths and candidates

Installed (`host_native/runtime/*_install.cpp`; local gains, instrumented, 333 MHz, vitaGL, garage entry): model walker
`0x0005E9B0` (animation root -4.8%/-5.0%); collision gather `0x000163D0` (5.08 → 3.82 ms with the matrix batch, update
-11.2% to -11.9%); material record `0x0005C840` (-2.0%/-2.6% a record); attachment `0x00015520` (-29%/-32% locally,
whole update -2.0%/-2.75%). Whole-frame transfer of a port's local share has been 0-29%; the private material port 388
(`0x00041BF0`, 4.0 ms a frame outside draws) gave -1.0% to +0.18% on the whole frame.

Named, not landed: the late callback `0x00080BD0` (2.31 ms an update); the rest of `0x0009E910` (1.55 ms); the sound
manager loop `0x00168550` (1.27 ms, 194 buffer-wrapper calls a tick); the vertex-constant dispatcher `0x0014DB70` (315
calls a frame; 3.84 ms a frame diagnostic); the object path `0x00081860` remainder (about 0.85 ms a call); the outer
traversal `0x0006B6A0`; per-record updates `0x0007EA80`; a tighter collision output bound (about 1,400 fallbacks after
the garage loads on desktop new_game); specialized native entries (`specs/2026-10-15-m16-specialized-native-entries.md`,
+152 KB of text, never measured). M16's lifetime audit 325 rejected pointer-only reuse of vertex snapshots: "raw Data
pointers escape, header/payload aliases remain writable, and no content generation closes all writes"
(`notes/2026-10-15-m16-game-thread-costs.md:574-578`). Census 328's byte sums count shared ranges twice and measure no
unique records (`:490-492`).

## 7. Threads, the scheduler and the runtime

| Thread | Created by | Runs guest code | Vita priority today | Affinity |
|---|---|---|---|---|
| main / render | the process | no | 160 (`SCE_KERNEL_DEFAULT_PRIORITY_USER`) | all |
| game (XAPI start `0x00147FB4`, loop `0x00013F80`) | `PsCreateSystemThreadEx` (`libs/xkrnl/src/ps_thread.cpp:156-211`) | yes | 160; 64 inside CRI's lock | all |
| CRI vsync ×2 (`0x0013B1C0`, `0x0013B230`) | the game | yes | 160 | all |
| CRI ADX/SVM server (`0x0013B2A0`) | the game | yes | 191 (Xbox -15 → LOW) | all |
| save / memory-unit threads | the game, later | yes | inherited | all |
| timer/DPC (vblank callback `0x0015F9D0`, xdsound's 10 ms mix clock) | xkrnl (`ke_timer_dpc.cpp:216-260`) | yes | 112, individual range, unpinned | all |
| xbox 1 kHz tick | xkrnl (`ke_time.cpp:47`) | no | 160 | all |
| SDL audio | SDL | no | its creator's minus 1 (`external/SDL/src/audio/vita/SDL_vitaaudio.c:204-213`) | all |
| libgxm display queue | libgxm | no | libgxm's | CPU2 (M17-D14) |

- SDL creates every thread with priority 0 (the creator's) and mask 0 (all CPUs) (`external/SDL/src/thread/vita/SDL_systhread.c:74-82`).
  xplat's four levels are SDL's Vita values: LOW 191, NORMAL 160, HIGH 112, TIME_CRITICAL 64 (`SDL_systhread.c:40-43`,
  `:116-133`); xkrnl maps Xbox increments onto those levels (`libs/xkrnl/src/ps_thread.cpp:19-27`). xplat cannot set a
  priority or a mask at creation (`libs/xplat/include/xplat/xplat.h:60-67`).
- xplat's audio is a push model: the mix clock queues samples with `SDL_PutAudioStreamData`, and SDL's device thread
  plays them (`libs/xplat/src/sdl/audio.cpp`). No underrun or late-tick counter exists in xdsound or xplat today.
- The scheduler (SDK System guide, "Thread management"): priorities 64 (highest) to 191; fixed priority, never time
  slicing: a running thread is preempted only by a strictly higher one, and equal priorities never yield. 64-127 are
  per-CPU individual queues, which each CPU serves first (pin such a thread to one CPU); 128-191 are one load-balanced
  common queue (use all CPUs). System-wide order is therefore not strict, and priority inversion is possible.
  `sceKernelChangeThreadPriority(uid, priority)` and `sceKernelChangeThreadCpuAffinityMask` take a thread's UID; MH3
  found that changing a started thread's affinity had no effect (section 8), while SDL changes priorities of running
  threads.
- Gameplay cores: the render thread is busy about 85% of one core (execute 17.8 of 20.9 ms with zero-copy, of which
  about 2.4 ms is fence-wait idle); timers and DPCs about 18% of a core (333 MHz); `SceShellMain` 157 ms a second on a
  core (ledger L1261); the third core's load is unmeasured. M17's census (frame-prep note Task F0, L647-699) was
  designed and never run.
- Running guest code on several host threads already works in normal mode: each thread has its own `Cpu`
  (`host_native/runtime/guest_calls.cpp:46`, `:156-173`), stack block, KPCR/TIB and TLS; translated code is re-entrant.
  A host-owned thread that calls guest code is adopted with a 0-byte TLS area, which the CRT's per-thread lookup
  `0x0017E3F8` reads in front of (the DPC thread shows the right recipe, `ke_timer_dpc.cpp:222-227`).
- xd3d8 is one unlocked global device (`libs/xd3d8/src/device.h:44-71`); only the vblank source is atomic.
- Store ordering: translated loads and stores are plain, with no barrier; `JSRF_RC_LOOP_BARRIER` is a compiler fence
  only. A hand-off between cores must go through host primitives.
- Emulated TLS: VitaSDK GCC 15.2.0 compiles `thread_local` to `__emutls_get_address` (checked with a probe). Sites:
  `libs/xkrnl/src/thread_context.cpp:17-21`, `libs/xkrnl/src/ke_dispatcher.cpp:19`,
  `host_native/runtime/guest_calls.cpp:46`, `libs/xd3d8/src/draw_recorder.cpp:300`, `host_common/lockstep/cri_glue.cpp:20-21`.
- Deterministic mode: one guest thread runs at a time under the run token; adopted host threads stay outside it
  (`libs/xkrnl/src/run_token.h:11-12`); the frame hash is taken in Swap (`libs/xd3d8/src/present.cpp:72`); catch-up is
  refused (`host_common/cli.cpp:625-627`); `--skip-draw-every` and the tick observers are deterministic-only and are the
  only deterministic path through unpresented ticks; the draw-tick hook is installed only when one of them, catch-up or
  an observer asks, and only runs without it are byte-identical (`host_common/pacing/draw_tick.h:22-23`).

## 8. MH3 (mh3-wii, a Vita recompilation of Monster Hunter 3)

MH3 runs game logic alone on a core, its 3D scene draw on a draw thread one step behind, packet replay on the render
thread, and everything else on a fourth core that a kernel plugin opens. Findings that bind JSRF:

- Pin at creation: changing a started thread's affinity had no effect (commits b0b42473, cfca66f1, fdf6e70a).
- "The Vita gives a spinning thread's core to no other thread of its priority" (commit 4eb06d8f): spin only on a core
  the spinner owns alone.
- A parked thread's wake took 0.1-1.9 ms on the devkit. The draw thread spins 1 ms for its next job (first 20 ms) and
  then parks; waits that must not lose a wakeup park on a semaphore, and every wait rechecks on a timeout, because
  pthread-embedded's condition variable can lose broadcasts (commits 508942c9, 84e199c3).
- QuiesceDraw: any device entry from a thread that does not own the draw waits for the draw in flight.
- Thread identity without TLS: the current thread is found by comparing the stack pointer with each thread's recorded
  stack range (`runtime/src/guest_worker.cpp`).
- No `thread_local` in the runtime (VitaSDK's emutls chain ends in `sceKernelGetTLSAddr`): TLS 73 KiB → 52 B per thread.
- `dmb` census: 7,431 → 2,988 barriers in translated code.

Measured on the devkit (444/222/222/166 MHz; separate builds and scenes, they do not add up): pipelined draw, logical
36.2 → 42.9 fps (logic+draw 11.3+14.0 → 11.9+8.8 ms); stage 1 (draw thread serialized) no change; PGO + ThinLTO (clang
21, a profile from armhf Linux) logical 57.4 → 65.1 (+13%), logic 11.79 → 10.49 ms; waits only where the draw reads
1.10 → 0.01 ms a frame; world-matrix split on a worker: with the draw inline it lost (logic -0.38 ms, draw +0.46 ms,
reading matrices from another core's cache). The game thread's IPC is 0.42, with 15% of cycles stalled on the I-cache
and 16% on the D-cache. MH3 does not claim bit-exactness for its overlapped path.

## 9. The free-roam translation defects

With the repository's translation at `a12967a`, `jsrf-native --deterministic --replacements none` on `route_m18.txt`
stops in garage free roam, about presented frames 3,400-3,530:

1. `game: unreachable path reached: recompiled code at 0x00100773: a switch target outside its table`.
   `sub_00100770` is `mov eax,[ecx+0x60]; jmp [eax*4+0x0021FF88]` with no bound check (checked 2026-10-18). The table
   in `.data` holds 12 rows: `0x001008E0`, `0x00100AB0`, `0x00100BB0`, 0, `0x001011B0`, `0x001011E0`, `0x00101370`,
   `0x00101410`, `0x00011C90` (a bare `ret`), `0x001015E0`, `0x00101600`, `0x00101A70`, then zeros. `symbols/calls.csv`
   marks only the rows that are Ghidra functions (`0x0021FF88`, `0x0021FF90`, `0x0021FF9C`, `0x0021FFA0`,
   `0x0021FFA8`, `0x0021FFB0`, `0x0021FFB4`), and `flow._switch` (`tools/recomp/flow.py:150-176`) stops at the first
   unmarked row, so the switch gets one case; its fallback walk would also stop at `0x00011C90`, outside its "near the
   jump" window. Every target is translated; only the dispatch is short. Six such tail-jump switches exist; the trace
   patched their defaults privately to an indirect tail call.
2. `TRAP native: no translation and no host function at 0x000FFFD0, called from 0x0001123E` (a draw slot +0xC call in
   `0x00011220`). `0x000FFFD0` is a real function (vtable entry `0x001D1CBC`, after `0x000FFD70`'s jump table
   `0x000FFFB0`; 1,509 B). Ghidra has a bogus `FUN_00100000` (1,461 B, `symbols/functions.csv:2871`) starting inside
   `0x000FFFFF`'s `movzx`, made a function by the flag constant in `test eax,0x100000` at `0x0001350E`, so
   `tools/recomp/gaps.py` rejects `0x000FFFD0` because its body runs into known code. In the translation `0x00100000` is
   a dispatch row with flags 3 (`kEntryFunctionStart | kEntryCallOnly`, `game/include/game/recomp/runtime.h:30-33`), and
   the manifest reports a broken x87 decode there; the hybrid host's `--recompiled` patches every call-only start whose
   5 bytes fit (`host/patch/recompiled.cpp:91-106`), so it would write a JMP into `0x000FFFD0`'s body.
3. `0x0004EF90` is `mov eax,[ecx+0x44]; cmp eax,0x15; jae <ret>; jmp [eax*4+0x001FA008]` (checked 2026-10-18): 21 rows
   (0-20) inside the bound; row 21 is `0x001CAAF0`, outside it. Its targets `0x00055600`, `0x0004F1C0`, `0x0004F250`,
   `0x0004F570`, `0x000556D0`, `0x0004F5D0` and `0x0004F670` have no translation at all. It did not fire on the route.

Bound forms: after `cmp r, n`, `ja`/`jbe` (the default taken above n) allow n+1 rows; `jae`/`jb` allow n rows.

Private fixed inputs: `C:/Users/jaylo/jsrf-wt/m18-trace-symbols/` and `C:/Users/jaylo/jsrf-wt/m18-trace-recomp2/`. The
repository fix (M18-D3) is being implemented on 2026-10-18 in the worktree `C:/Users/jaylo/jsrf-wt/recomp-coverage`
(branch `claude/wt-recomp-coverage`).

## 10. Platform and toolchain facts checked 2026-10-18

- The SDK's System guide, "Thread management": "the `TPIDRURW` thread register is zero-initialized, context-switched,
  and free for application use". A disassembly scan of VitaSDK's `libc.a`, `libpthread.a`, `libgcc.a` and `libgcov.a`
  (GCC 10.3.0 and 15.2.0), `libSDL3.a` and `libvitaGL.a` found no CP15 c13 access at all.
- VitaSDK ships `arm-vita-eabi-gcov`, `arm-vita-eabi-gcov-dump` and `arm-vita-eabi-gcov-tool` (profile merge). Its
  `libgcov.a` (GCC 15.2.0) is built without libc (checked 2026-10-20): `__gcov_init`, `__gcov_dump` and
  `__gcov_reset` are each `bx lr`, the value and time profilers (`__gcov_indirect_call_profiler_v4`,
  `__gcov_time_profiler_counter`) are absent, and only the merge functions and the freestanding serializers
  `__gcov_info_to_gcda` and `__gcov_filename_to_gcfn` are real code. A profile is written through those (spec M18-D6's
  probe note).
- The main thread's priority and stack are set by the weak globals `sceUserMainThreadPriority` and
  `sceUserMainThreadStackSize` (SDK System guide); the native host sets only the stack today
  (`host_native/vita/budget.cpp:120`).
- SDL3's audio stream get-callback runs on SDL's audio device thread when the device needs data; its
  `additional_amount` is what the stream lacks beyond what is queued.

## 11. Sources

The four reader reports (2026-10-17, outside the repository): `C:/Users/jaylo/jsrf-wt/m18-mh3.md` (MH3),
`m18-coupling.md` (the word-level trace; its raw dumps, `rep_<window>.txt`, `route_m18.txt` and scripts in
`C:/Users/jaylo/jsrf-wt/m18-run/`; the private tracer in `C:/Users/jaylo/jsrf-wt/m18-trace`), `m18-costs.md` (costs),
`m18-runtime.md` (runtime and threads). The trace ran a private `jsrf-native` x64 build over `TrackedMemory` with a read
hook, call/leave hooks and a tracer (`host_native/runtime/m18_trace.cpp`, never committed), deterministic, unpaced,
`--replacements none`, `--renderer null`, from a warm userdata snapshot.
