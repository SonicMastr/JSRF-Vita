# Jump tables, a wrong Ghidra start, and the translation's coverage guard (2026-10-18)

M18's coupling trace (its route is now `tests/integration/inputs/garage_free_roam.txt`: `fast_route213` plus the
garage talk and skating) stopped `jsrf-native --deterministic --replacements none` in garage free roam. This note
records what the recompiler missed, what changed in `tools/recomp/`, how the build now proves the gaps are closed, what
a whole-binary audit of the translation found, and what the guard still leaves unchecked and why. Evidence is from the
XBE (capstone), `symbols/`, and runs on the PC.

## What stopped the run

1. `recompiled code at 0x00100773: a switch target outside its table`. `0x00100770` is `mov eax, [ecx+0x60] ;
   jmp [eax*4+0x0021FF88]`: a state dispatch with no bound check, through a table in `.data` (`0x001008E0`,
   `0x00100AB0`, `0x00100BB0`, 0, `0x001011B0`, ...). `flow._switch` took rows only while calls.csv marked them, and the
   export writes a `data` row only where Ghidra has an instruction: `0x0021FF8C`'s `0x00100AB0` is a function the
   translator found itself, so the switch had one case. Seven such state dispatches exist (`0x00085480`, `0x000C3D90`,
   `0x000DAA40`, `0x00100770`, `0x00101180`, `0x00101190`, `0x001011A0`).
2. `TRAP native: no translation and no host function at 0x000FFFD0`. `0x000FFFD0` is a real function, row
   `0x001D1CBC` of the vtable `0x001D1CB0` (the class's vtables lie end to end from `0x001D1BF0`). Ghidra has
   `FUN_00100000` (1,461 bytes) instead, made from the constant in `test eax, 0x100000` at `0x0001350E`; it starts inside
   `0x000FFFD0`'s `movzx ecx, byte ptr [eax+0x1005c4]` at `0x000FFFFF`. Discovery (`gaps.py`) refused `0x000FFFD0`
   because its body ran into `FUN_00100000`'s code, and `FUN_00100000` was call-only, so the hybrid host's
   `--recompiled` would have patched a JMP into the MOVZX.
3. `0x0004EF90` (`cmp eax, 0x15 ; jae ; jmp [eax*4+0x001FA008]`, 21 states): its rows outside its 208 bytes
   (`0x00055600`, `0x0004F1C0`, `0x0004F250`, `0x0004F570`, `0x000556D0`, `0x0004F5D0`, `0x0004F670`) had no dispatch
   entry. They were translated, as labels that `f_0004EF90` absorbed, so this one could not trap; they are functions of
   their own now (below).

The CRT's memmove (`0x0017CEC0`) had a worse latent gap: three of its table jumps (`0x0017CF0D`, `0x0017CF14`,
`0x0017D09D`) were no switch at all, because their tables start with a row that is not code or are indexed below the
table's address, so the translation sent them through the dispatch table to labels with no entry; and `0x0017D082`
had one case of eight. Any misaligned or short copy would have stopped a native run.

## Table jumps (`tables.py`, `flow.py`)

A table jump's rows come from the checks on every path to it, searched back over the function's predecessors once its
walk is done (and over the edges decoded so far during the walk, to know which rows to follow):

| Form | Rows |
|---|---|
| `cmp r, n ; ja` (fallen through), `cmp r, n ; jbe L` (taken) | 0 .. n |
| `cmp r, n ; jae`, `cmp r, n ; jb L` | 0 .. n-1 |
| `cmp r, r2` with `mov r2, imm` on every path (`0x00026780`: EBX = 0x2C) | as above, n the largest |
| `movzx r, byte ptr [r2 + bytes]` after the check | the bytes the check's range picks |
| `and r, mask` (also with a register holding a constant: memmove's `mov edx, 3 ... and edx, ecx`) | 0 .. mask |
| `neg r` after `cmp r, n ; jb` (memmove `0x0017D082`) | 0, -1 .. -(n-1): before the table |
| `sub r, n ; jb L` (memmove `0x0017CF14`) | -n .. -1 |

A merge's rows are the union of its paths' (memmove reaches `0x0017CF1C` from four checks). A path that reaches no
check, or that crosses a call or anything else that writes the index, leaves the jump unbounded; a branch on another
register is passed over. A compare whose rows are not all code is rejected: `0x001958D9`'s byte table is indexed from
a base the compiler lowered by the index's known minimum.

With no bound, rows are read from the table's start while the export marks them, or they are zero or a known start
(read again after discovery, which finds `0x00100AB0` and the others), trailing zeros dropped; failing that, while
they are code near the function (memmove's tails, as before).

Every table jump now reads the live row and switches on it: a row that is a label of the function is a `goto`, one
that is another function's entry or lies outside the function's extent is a tail call, a zero row stops (the original
would jump to 0), and any other row, which the game wrote into the table later (`.data`), is
`JSRF_RC_TAIL_INDIRECT` through the dispatch table. With values on the static x87 stack that last case stops instead.
A row outside its function's extent that starts no known function becomes an entry of its own (29 on the XBE, flags 0:
the hybrid host never patches them); `0x0004EF90`'s seven are found by discovery through their table rows instead.

On the XBE: 471 table jumps, 451 bounded and 20 unbounded: the seven state dispatches, the rejected `0x001958E0`, and
twelve whose bound the search does not see (an offset after the check, `lea ecx, [eax-1]` at `0x00198034` or
`sub edx, 0x2a` at `0x00193923`; a constant pushed and popped, the CRT's `_output` at `0x0017F4F8`; a bound register
set out of reach, `cmp eax, ebp` at `0x0009B84C`; a call on one path, `0x00046231`; the D3D format dispatches at
`0x00192C7F` and nearby). The manifest lists them as `unbounded`. Their rows come from the evidence above, and the
default covers any other row.

## Starts inside another function's instruction (`gaps.py`, `recomp.py`, `host/patch/recompiled.cpp`)

A discovery candidate whose instruction runs over the known start at its gap's end claims that start's code: the gap
is taken again without it, and the candidate is a function when its body fits. `0x000FFFD0` is found with its 1,509
bytes (`claimed 0x00100000` in the manifest). The translator then demotes every entry that lies strictly inside
another translated function's instruction: it keeps its translation (x86 code that reached it would run those bytes so)
but is neither a function start nor call-only. On the XBE that is `0x00100000` alone. Each dispatch entry also carries
the bytes of code decoded from it with no gap (`DispatchEntry::code_bytes`), and `plan_recompiled` never patches a
call-only row inside another translation's code (its log line counts them), which holds a stale translation to the
same rule.


## The coverage guard (`coverage.py`)

The manifest ends with a coverage report, and the generation fails (`missing` lines, exit code 1) when a target the
game reaches through data has no translation. Five kinds must resolve, each to a translated entry or a function the
build leaves to the host:

| Kind | What the guard reads | XBE |
|---|---|---|
| A table jump's case | the rows of `tables.py` (above): a label decoded in its function, or a tail call | 471 jumps (451 bounded, 20 unbounded), 3,043 cases, 89 tail calls |
| A vtable row | the run of code addresses from each data address a constructor stores at `[reg]` (the export's own vtable rule) | 5,416 rows |
| A call table's row | `call dword ptr [index*4 + table]`, or a row loaded into a register that is called or jumped to next, along the fall-through of a null check (`mov eax, [eax*4 + 0x1EC0F0] ; test eax, eax ; je ; call eax` at `0x00025324`). Rows within the bound `tables.find_bound` gives; with none, the run of code addresses and single zeros from the table, up to another table's start (a call table, a table jump's rows, a vtable) or two zeros | 142 tables (11 bounded, 131 unbounded), 2,172 rows |
| A function pointer's value | `call`/`jmp dword ptr [variable]` in `.rdata`/`.data`, outside the kernel's thunk table: the variable's initial value and every immediate stored there | 10 pointers, 9 values |
| A registered routine | the routine arguments of `CreateThread` (2), `_atexit` (0), `PsCreateSystemThreadEx` (5, 9), `KeInitializeDpc` (1), `KeInitializeApc` (2-4), `KeInitializeInterrupt` (1), `NtQueueApcThread` (1), `KeSynchronizeExecution` (1) when pushed as immediates, and the immediates stored in the block before `HalRegisterShutdownNotification` and `XRegisterThreadNotifyRoutine`, which take a record. Position matters: at `0x001A7299` the first argument of `KeSynchronizeExecution` is DSOUND's interrupt object `0x001BA680`, data in DSOUND's section | 54 routines |

The report also lists every aligned `.rdata`/`.data` dword that holds a code address, with what lies there: 8,503
entries, 656 inside an instruction, 404 instruction starts inside a function, 81 no translated code, 2 table rows.
Nothing is missing on the XBE. With discovery's claim turned off the guard fails with
`missing 0x000FFFD0: row 0x001D1CBC of the vtable at 0x001D1BF0, with no translation`.

The translation grew from 8,942 entries (1,300 found) to 8,979 (1,308 found, 29 table rows, one demoted start); seven
functions keep a dynamic x87 stack, as before. `TRANSLATION_FORMAT` was 5 here (2: table jumps, 3: claimed and demoted
starts, 4: the guard, 5: call tables, function pointers and registered routines; 6 since M18 T5.2's x87 stores; 7
since T5.3's indirect calls, which read the operand before the push and check the indirect-call table at the site): a
`JSRF_RECOMP_DIR` build takes only a translation that passed the whole guard.

## The whole-binary audit

A read-only audit of `a12967a`'s translation (private, `C:/Users/jaylo/jsrf-wt/recomp-audit/`: scripts and tables that
hold disassembly of the XBE, never committed) classed every indexed jump and call (603 sites), every code-range value in
data, code immediates and displacements (2,914 references to 1,640 targets), every callback immediate (1,226) and every
start that lies inside another instruction. It found 26 targets the translation could reach and did not have, in nine
mechanisms, all fixed above: the four short state switches (`0x00100773`: `0x00100AB0`, `0x00100BB0`; `0x00101183`:
`0x00101410`; `0x00101193`: `0x001015E0`; `0x000C3D93`: `0x000C42E0`, the table's ninth row, which the export did not
mark), the four table jumps of memmove (`0x0017CF0D`, `0x0017CF14`, `0x0017D082`, `0x0017D09D`, 17 targets), and
`0x000FFFD0` with its own switch at `0x00100006` (`0x0010000D`, `0x001005A7`, `0x001005AE`); and the bogus start
`FUN_00100000`. It confirmed that the 21 rows of `0x0004EF90` were all translated (as labels; they are entries now).

Its scripts, re-run over this branch's translation (8,979 entries; `C:/Users/jaylo/jsrf-wt/recomp-audit2/`), find no
reachable target without a translation. What they still list is in the exemptions below, plus 57 rows of five unbounded
jump tables (`0x0002C390`, `0x000348D0`, `0x00035670`, `0x00037580`, `0x00129341`) past where the audit's run of a
table ends: each is a case of the same function's next table jump (the tables lie end to end), so it is translated;
and the demoted translation of `0x00100000`, whose seven instruction starts overlap those of `0x000FFFD0`, as intended.

## What the guard does not require, and why

1. **Rows of a table jump with no bound past the rows it read (20 jumps).** The seven state dispatches (`0x00085490`,
   `0x000C3D93`, `0x000DAA5D`, `0x00100773`, `0x00101183`, `0x00101193`, `0x001011A3`) index a table by an object's
   state and have no check; `0x001958E0` is the rejected compare; and twelve have a check the search does not model: an
   offset after it (`lea ecx, [eax-1]` at `0x00198034`, `sub edx, 0x2a` at `0x00193923`), a bound register set out of
   reach (`cmp eax, ebp` at `0x0009B84C` and `0x0009B8DE`, `cmp ecx, ebp` at `0x001384C8`), a path that bypasses the
   check (`0x0011A7EB` to `0x0011A7FA`, `0x00046213` to `0x00046231`), the state of the CRT's `_output` from
   `sar eax, 4` of its class table (`0x0017F4F8`, `0x0017FD77`), and four D3D dispatches on a byte of a surface or
   format record (`0x00192C7F`, `0x00192D9B`, `0x00193926` in `D3DDevice_Clear`, `0x00193F80`). Their rows are the
   export's marks (Ghidra's own switch recovery, which bounds a table to mark it), zero rows and known starts; the
   audit's independent reading of the same tables found no other row. A row the game selects that is no case goes
   through the dispatch table: an entry is reached, and a label of the function stops a native run with
   `TRAP native: no translation and no host function at <row>`, naming it. The jumps with cases inside their function
   are the ones that would stop: `0x0009B856`, `0x0009B8E8`, `0x00198037`, `0x00193926`, `0x0011A801`, `0x001384CD`,
   `0x0017F4F8`, `0x0017FD77`, `0x00046231`.
2. **Call tables the guard cannot read.** Tables the game fills at run time (`call [eax*8 + 0x00258560]` at `0x000ED044`
   and `call [eax*8 + 0x00258778]` at `0x000F6A88`: {function, object} records in `.bss`, written from registers), a
   table whose address is in a register (`call [edx + eax*4]` at `0x000CD1E9`, `edx` from `[esi+0x74]`), and the
   `call [ebx + esi*4 + 8]` of `__local_unwind2` (`0x0017C38E`, exception unwinding). The only table of 8-byte records
   with static rows is XPP's `0x001BC938`, whose callbacks are dead (the host replaces XPP's input functions) and
   untranslated, so the guard reads 4-byte rows only.
3. **Function pointers set from registers.** CRI's `0x0026A480` and `0x0026A484` (`jmp [variable]` at `0x00142EF0` and
   `0x00142EB2`) have no store in translated code: CRI sets them through a pointer. `0x002653B0` holds the
   unhandled-exception filter that XAPI's `0x00147E60` returns when the CRT swaps in its C++ filter `0x0018071A` (an
   exception path). The audit found every immediate that reaches them to be an entry.
4. **Data that only looks like an address.** The 656 data references inside an instruction, 404 at an instruction start
   inside a function and 81 to no translated code, and the code immediates of the same kinds, are NV2A method words
   (`0x0004xxxx`), sizes and flags (`0x00100000`), D3D and DSOUND data addresses in code sections, and exception
   records. The audit judged each one; none is called.
5. **Exception handlers (42 targets).** `_except_handler3` (`0x001804A0`), 15 SEH `__except`/`__finally` blocks, 22 C++
   catch handlers, the catch continuation `0x00160785` and the unwind labels of the CRT. jsrf-native implements
   `RtlRaiseException` and `RtlUnwind` only on x86 (`libs/xkrnl/src/implementations.cpp`), so a guest exception stops at
   the raise before any handler would run; the hybrid host runs handlers as x86. They need translating once native
   exception dispatch exists.
6. **`OutputDebugStringA`** (`0x001473E1`, `redirect=yes` with no host replacement) is translated, but its `int 0x2d` at
   `0x0014740C`, the print service of the kernel debugger, is an instruction the translation stops at, and the hybrid
   host runs the original, which neither host's kernel serves. Only diagnostic paths call it (`0x0006EBA8`,
   `0x000C0537`, `0x000C057A`, `0x001810CD`), and no route reaches them. It is no coverage gap: a host replacement (the
   XDK route of spec M2) would remove it.
7. **19 `int3` after calls that never return** (`ExitThread`, `HalReturnToFirmware`, the C++ throw helper `0x0017D5F9`,
   `KeBugCheck`) and the code after them: reached only if the call returns.
8. **XPP's USB-stack callbacks** (`0x001BCAA3`, `0x001BD853`, `0x001BE0B4`, `0x001BE689`, `0x001C213A` and the records
   of `0x001BC938`): the XPP driver never runs, since the host replaces `XInitDevices`, `XGetDevices`, `XInputOpen` and
   the rest.

## Verification

The trap, before and after: `jsrf-native --deterministic --unpaced --renderer null --replacements none` over
`garage_free_roam.txt` from the M18 warm userdata stopped with the repository's translation (`a12967a`, format 1) just
after frame 3,001 (`recompiled code at 0x00100773: a switch target outside its table`; the `0x000FFFD0` trap comes
later on this route, and the guard above names it), and runs to `run-for elapsed` with this branch's.

Every run below is deterministic, unpaced and `--renderer null`, from a copy of the same warm userdata (the M18
snapshot, made by `jsrf.exe` with `new_game.txt`), on the debug builds of this branch (format 5, 8,979 entries):

| Run | `garage_free_roam.txt`, `--run-for 160` | `rokkaku_stage.txt` (now `garage_skate.txt`), `--run-for 190` |
|---|---|---|
| hybrid, pristine: `--replacements none --stack-scrub` | exit 0, 9,591 frames, 497 s | exit 0, 11,389 frames, 536 s |
| hybrid, `--recompiled all --stack-scrub` (8,480 translations on, 6,785 patched) | equal to the pristine hash log on all 9,591 frames | equal on all 11,389 frames |
| hybrid, `--recompiled all` (every decompiled function on) | exit 0, 316 s | exit 0, 342 s |
| `jsrf-native`, every override on (318 decompiled functions) | equal to the hybrid `--recompiled all` hash log on all 9,591 frames, 126 s | equal on all 11,389 frames, 116 s |
| hybrid, `--recompiled all --stack-scrub --ab recompiled --ab-every 1` | exit 0 (no exit 5), 1,997 s: 36,568,459 comparisons of 682 functions, 49,482,064 calls not compared (they called out); equal to the pristine hash log on all 9,591 frames. Free roam starts near frame 3,400, so about 100 of its 160 virtual seconds are garage free roam | |

On the hybrid host a found function such as `0x000FFFD0` is never patched (it is not call-only), so x86 code reaches its
original; its translation runs on `jsrf-native`, whose runs match the hybrid's frame for frame.

With no decompiled function on either host (`--replacements none`), `jsrf-native` matches the hybrid host's
`--recompiled all` run on all 9,591 and 11,389 frames too, and its free-roam run, the M18 trap's command, ends with
`run-for elapsed` (exit 0).

Builds and suites: both presets build warning-free with `-Xbe` (`win-x64-debug`, `win-x86-debug`). With `JSRF_XBE`
set, ctest passes: `win-x64-debug` 17 of 17 (179 s), `win-x86-debug` 28 of 28 (3,594 s), among them
`integration_diff`, `integration_recomp` (`--recompiled all` against the pristine hash log, and `--ab recompiled`),
`integration_native` and `integration_save`. `scripts/portable_check.sh` passes (GCC, Clang, GCC with FMA and scalar
GCC, 3 of 3 tests each; ARMv7 compiles; AArch64 is not installed). The Vita production build from the repository alone
(the private fold-stage `stageb.sh`: `scripts/vita_build.sh Release` with this branch's format-5 translation as
`JSRF_RECOMP_DIR`) builds `jsrf.self` and the VPK, 369 steps, no warning, with the production vitaGL archive (direct
compressed uploads and the verified shader cache on). Nothing ran on the devkit.

## The stage route (`dogenzaka_stage.txt`, 2026-10-18)

`rokkaku_stage.txt`, verified above as "the stage", never left the garage. The device run's scene signature showed it
(window t5500-6500 last opened `\??\Z:\Media\Event\TalkEvent\TalkCam.bin`, as free roam does, at 112 draws a frame),
and hybrid probes agree: from about frame 4,600 `garage_free_roam.txt`, and so that route's first half, skates into a
garage passage signposted for Rokkaku-dai Heights and pushes into its end wall near (-251, -35, -243). The warm snapshot
holds no save (`hdd/UDATA/5345000a` has only `SaveImage.xbx`, `TitleImage.xbx` and `TitleMeta.xbx`), so every route
plays a new game, which starts the garage tutorial (mssn0101), and Rokkaku-dai Heights opens only in Chapter 2. The
file is `garage_skate.txt` now, described as what it is, and is in no ctest. `dogenzaka_stage.txt` reaches the first
stage a new game can: Dogenzaka Hill (Stg12, mission mssn0110).

**What it plays.** The game polls port 0 once a tick, so the tick (`*(*(0x0022FCE0)+0x87E0)`) is the poll less 2.

| Ticks | What | Files it opens (under `Media\`) |
|---|---|---|
| 1,668 | New Game: the garage tutorial | `Mission\mssn0101`, `Stage\Stg00_*` |
| 2,438-11,520 | Corn's talk; Gum's (RT beside her); one jump, then three; two grinds (the first up a rail to y = 101); "Collect 10 Spray Cans!" in the channel; the tag in the pit; the rail out of the pit; the cans by the start point; the boost dash | `Event\TalkEvent\TE002`, `TE005`, `TE006` |
| 11,598-12,638 | Gum's, Roboy's and Corn's talks, A every 12 ticks | |
| 12,638-21,308 | the Jet Set Radio broadcast, which no button skips (A, B, X, Y, START, BACK, black and white tried) | `Mission\mssn0196`, `Event\Event\e200`-`e206`, `Enemy\Keikan`, `Hayashi`, `Patcar`, `Stage\Custom\Stg08_*`, `Z_ADX\DJ_Demo\djv001_*` |
| 21,308-22,108 | the hub (mssn0100); from tick 21,598 the player jumps the deck's railing, crosses the bridge over the pit and leaves by the alley signposted for Dogenzaka Hill, east of the start point | `Mission\mssn0100`, `Event\TalkEvent\TE000`, `TE010`-`TE014`, `TE021`-`TE024`, `Stage\Stg00_*` |
| 22,108-23,958 | Dogenzaka Hill loads and plays its opening broadcast; the player skates in to (3378, 189, 1622) | `Mission\mssn0110`, `Event\Event\e001`, `Event\TalkEvent\TE221`, `Player\Beat`, `Enemy\Keikan`, `Barricad`, `StgObj\StgObj31`, `CarObj01`, `Disp\map\stage01`, `People\People01`, `Stage\Stg12_.bin`, `Stg12_t`, `Stg12_00`-`08`, `Z_ADX\BGM\s_set_01a`, `Event\Event\e002`, `Z_ADX\DJ_Demo\djv002_01`-`04`, then `Event\TalkEvent\TE015` |
| 23,958-25,598 | free play: down the hill road and back up it twice, a jump every 70 ticks, tricks, traffic and pedestrians, and four short grinds on the median rail (actions 0x4C and 0x48 near ticks 24,140, 24,680, 25,030 and 25,520) | |
| 25,598 on | the player stands in the stage to the run's end (frame 25,475, tick 26,060, at `--run-for 425`) | |

Hybrid probes (frames run about 580 below ticks here) show frame 21,600 at the alley's "Dogenzaka Hill" banner, 22,000
the opening broadcast's street, 23,200 "Cover Dogenzaka Hill in paint!" on the road, and 23,450-25,400 the player on
Dogenzaka Hill's street: tricks (Method, Farside Mizsou, Stab Soul), sparks on the median rail at 24,450, knocked down
by a taxi at 24,200, then standing on the road. The stage window is ticks 24300-25300; jsrf-native's scene signature
there is 216.7 draws and 2.55 MiB of runs a frame, last file `TalkCam.bin` (garage free roam: 86.7 draws).

**How it was made.** The steering is recorded, not written: a local build (never committed) read the player through
the game object and held the left stick toward waypoints in deterministic runs, and `--record` wrote what the game
read. Played back, the recording gives the same position at every traced poll. Facts found on the way (deterministic
hybrid runs and dumps at frames 7,180-7,420, 9,560, 22,900 and 25,000):

- The player is `*(*(0x0022FCE0)+0x148)` (game object +0x148): position at +0x13C/+0x140/+0x144, heading at
  +0x34C/+0x354, action at +0x11C (7 skating, 0x48 grinding, 0xAA in a talk), spray cans at +0xFA0.
- The tutorial's 62 cans are placed when "Collect 10 Spray Cans!" starts (tick 6,988): records of 0x54 bytes from
  `0x05CB32F0` on this route, position first, +0x18 = 1 while the can is there. A record with +0xC = 1 is worth 5
  (the rail's can at (239, 81, 342)).
- The round-mark tag in the pit took 14 sprays, a can each, all the cans the route had. The boost-dash step needs 10
  cans and B (mssn0101's line at `0x04DABCFF` on this route: "with 10 spray cans, press the B button"); the rail out of
  the pit gives 8, the cans by the start point the rest.
- Dogenzaka Hill: north of the spawn past about z = 1,800 near x = 3,170 leads back to the garage (mssn0100 loads
  again), and a talk (`TE015`, about 1,000 ticks) starts near (3,466, 1,595); the loop stays south-west of both.

**Normal mode.** The device runs the route paced and not deterministic, where a load can take a different number of
ticks. On the PC, two paced normal-mode runs of the route (traced every 10 ticks) matched the deterministic run's
positions from the garage to the stage's skate-in (tick 23,768), except that the hub's player appeared up to 10 ticks
later (in place by tick 21,518, where the hub's inputs start at 21,598); they opened Dogenzaka Hill's files at the same
ticks and were within half a unit of the deterministic run at tick 24,000. A paced run of an earlier version under heavy host load reached the hub 10 ticks late; that version's
hub inputs began as the player got control, and inputs that start even 5 ticks early miss the exit, while a start 5 to
400 ticks late reaches it. So the hub inputs now start 100 ticks after control. The stage's play is recorded steering
too: started 10 to 40 ticks early or 10 to 80 late (the skate-in moved by 1-2 ticks in normal mode), it stays in
Dogenzaka Hill through the stage window in every case tried, but its path differs, and in one case it is heading for
the garage exit when the stick is released.

**Verification** (debug builds of this branch with the two fixes below, deterministic, unpaced, `--renderer null`,
`--run-for 425`, from copies of the M18 warm snapshot):

| Run | Result |
|---|---|
| hybrid, pristine: `--replacements none --stack-scrub` | exit 0, 25,475 frames (tick 26,060), 1,271 s on a shared machine |
| hybrid, `--recompiled all --stack-scrub` (8,480 translations on, 6,785 patched; every decompiled function on) | exit 0, 1,011 s; the game object and the heap equal the pristine log on all 25,475 frames, the game globals up to frame 7,339, then differ in `0x00265150` alone (item 3; dumps at frames 7,340 and 25,400) |
| hybrid, `--recompiled all` (every decompiled function on) | exit 0, 616 s |
| `jsrf-native`, every override on | equal to the hybrid `--recompiled all` log on all 25,475 frames, 235 s; scene t24300-25300: 216.7 draws and 2.55 MiB a frame, last file `TalkCam.bin` |
| hybrid, `--recompiled all --replacements none` | exit 0, 640 s |
| `jsrf-native`, `--replacements none` | equal to it on all 25,475 frames, 192 s (before item 2's fix it differed from frame 11,459) |
| hybrid release, `--recompiled all --stack-scrub --ab recompiled --ab-every 1` (before the fixes) | exit 5 at `f_0015F6B0`, call 1,978, on MXCSR (item 3) |
| the same with `--ab recompiled:10000-15F600,recompiled:15F800-200000`, `--run-for 200` | no exit 5: 43,265,913 comparisons of 703 functions, 54,007,281 calls not compared (they called out) |

Builds and suites: `win-x86-debug`, `win-x64-debug` and `win-x86-release` build warning-free with `-Xbe`; the unit
tests pass on both debug presets (2,413 and 2,273 cases) and the translator's (53); with `JSRF_XBE` set,
`integration_recomp` (537 s) and `integration_native` (1,253 s, the stage route included) pass; and
`scripts/portable_check.sh` passes (GCC, Clang, GCC with FMA and scalar GCC; ARMv7 compiles; AArch64 is not
installed). Nothing ran on the devkit.

**What the route found in the recompiler and the decompiled code.**

1. No trap and no missing translation: jsrf-native runs the whole route, the stage included, and the coverage guard
   above needed no new row.
2. The PC's SSE arithmetic did not keep SSE's NaN priority. `0x001BAC00` (MMATRIX's vector transform) is
   `MULPS splat(x), row` (y, z likewise), `ADDPS` of the products, and when both operands are NaN SSE returns the first
   one's. At frame 11,459 the route sends a vector of positive NaNs through a matrix of FP indefinite, and the original
   writes `0x7FC00000` (nine floats at `0x05D039C8` on this route). Two PC paths wrote `0xFFC00000` there, because the
   compiler had swapped commutative operands:
   - the decompiled `matrix::transform_vector`: MSVC x86 compiled `Float4::splat(x) * row` as `MULPS row, splat(x)` and
     the last sum the other way round (pristine against replacements: heap hashes differ from frame 11,459;
     `tools/bisect_replacements.py` named it among 318 in 10 runs);
   - the translation's scalar helpers on the hybrid host (`game/include/game/sse_arithmetic.h` kept the PC's raw
     hardware result): the x86 build's `f_001BAC00` wrote `0xFFC00000`, the x64 build's `0x7FC00000`, so jsrf-native
     and the hybrid host differed with `--replacements none` (dumps at frame 11,459: those nine dwords only).

   Both now resolve a NaN result by SSE's rule on every host, as the NEON and scalar backends already did (M15-D13):
   Float4's SSE backend with CMPUNORDPS and MOVMSKPS and a per-lane fix only when a lane is NaN, the helpers with
   their integer test. Tests first: `matrix: transform_vector keeps SSE's NaN priority, the first operand's NaN before
   the second's` and `the SSE result helper keeps the first operand's NaN even when the hardware swapped the operands`
   failed before and pass after. The fixture `transform_rows` (0x001BAC00's pattern) and a dot-product case with NaNs
   in both operands check the same rule through translated code; on this compiler they pass either way, since a
   fixture's small function is not register-starved the way the real one is. The translator's output is unchanged,
   so `TRANSLATION_FORMAT` stays.
3. M13-D6's documented MXCSR deviation shows on this route for the first time. From frame 7,340 (tick 7,612, the cans
   in the channel) the hybrid host's `--recompiled all` runs differ from the pristine run in one dword of the game
   globals, `0x00265150`: `0x1FB2` against `0x1FA0`. The game's one STMXCSR (`0x0015F0F1`, in `FUN_0015F0F0`) stores
   MXCSR there; the original's SSE work had set DE and UE by then, and the translation does not collect the flags its
   own SSE work would set. `FUN_0015F0F0` reads only the rounding control (`test ah, 0x60`), so nothing the game does
   changes, but the hash differs on every later frame. `--ab recompiled --ab-every 1` stops at the same place:
   `f_0015F6B0 differs from the original at call 1978 (ESP 0x040DFD84): MXCSR original 0x00001FA2, translation
   0x00001FA0` (DE). `0x0015F6B0` evaluates a four-point spline (MULPS and ADDPS of a basis row by four control points)
   and here multiplies a denormal. Making the comparison hold would mean tracking DE (a denormal operand) and UE (a
   tiny, inexact result) in every translated SSE operation on every host, the Vita's included; that is a decision for
   spec M13-D6 and is not taken here. With `0x0015F600`-`0x0015F800` left out, every-call A/B of every other
   translation over the route's first 200 virtual seconds (to frame 11,400, where the broadcast begins) found no
   difference.
   Later on the route a second function shows the same deviation (M18 T5.3's checks, 2026-10-19, every 64th call,
   scrubbed): with `0x0015F600`-`0x0015F800` left out, `--ab recompiled` stops at `f_0015F3F0` call 83,328 (frame
   13,698) on the same DE and UE flags. Its own SSE work leaves those flags in the original's MXCSR, as `0x0015F6B0`'s
   does, and the translation does not collect them. With `0x0015F000`-`0x0015F800` left out the stage runs to its end (all 25,475 frames): 2,635,585
   comparisons of 930 functions, no difference, and the hash log equals the `--recompiled all` run's. Leave that range
   out of A/B on this route until M13-D6 decides whether the translation tracks DE and UE.
