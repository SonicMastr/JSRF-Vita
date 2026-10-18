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
functions keep a dynamic x87 stack, as before. `TRANSLATION_FORMAT` is 5 (2: table jumps, 3: claimed and demoted
starts, 4: the guard, 5: call tables, function pointers and registered routines): a `JSRF_RECOMP_DIR` build takes only
a translation that passed the whole guard.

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

| Run | `garage_free_roam.txt`, `--run-for 160` | `rokkaku_stage.txt`, `--run-for 190` |
|---|---|---|
| hybrid, pristine: `--replacements none --stack-scrub` | exit 0, 9,591 frames, 497 s | exit 0, 11,389 frames, 536 s |
| hybrid, `--recompiled all --stack-scrub` (8,480 translations on, 6,785 patched) | equal to the pristine hash log on all 9,591 frames | equal on all 11,389 frames |
| hybrid, `--recompiled all` (every decompiled function on) | exit 0, 316 s | exit 0, 342 s |
| `jsrf-native`, every override on (318 decompiled functions) | equal to the hybrid `--recompiled all` hash log on all 9,591 frames, 126 s | equal on all 11,389 frames, 116 s |
| hybrid, `--recompiled all --stack-scrub --ab recompiled --ab-every 1` | exit 0 (no exit 5), 1,997 s: 36,568,459 comparisons of 682 functions, 49,482,064 calls not compared (they called out); equal to the pristine hash log on all 9,591 frames. Free roam starts near frame 3,400, so about 100 of its 160 virtual seconds are free roam and the stage | |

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
