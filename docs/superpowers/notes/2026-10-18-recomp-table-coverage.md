# Jump tables, a wrong Ghidra start, and the translation's coverage guard (2026-10-18)

M18's coupling trace (private, `route_m18.txt`: `fast_route213` plus garage talk and skating) stopped
`jsrf-native --deterministic --replacements none` in garage free roam. This note records what the recompiler missed,
what changed in `tools/recomp/`, and how the build now proves the gaps are closed. Evidence is from the XBE (capstone),
`symbols/`, and runs on the PC.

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

The manifest now ends with every table jump (rows, bound, cases, tail calls, zero and non-code rows) and every aligned
`.rdata`/`.data` dword that holds a code address, with what lies there. Most non-entries are data that looks like an
address, so only two kinds must resolve, and the generation fails (`missing` lines) when one does not:

- a table jump's case (a label decoded in its function, or a tail call that reaches a translation or a function the
  build leaves to the host);
- a vtable row: the run of code addresses from each data address a constructor stores at `[reg]`, the export's own
  vtable rule.

XBE counts: 471 table jumps, 3,043 cases, 89 tail calls; 8,503 data references to entries, 656 inside an instruction,
404 to instruction starts inside a function, 81 to no translated code, 2 to table rows; 5,416 vtable rows; nothing
missing. With discovery's claim turned off the guard fails with
`missing 0x000FFFD0: row 0x001D1CBC of the vtable at 0x001D1BF0, with no translation`.

The translation grew from 8,942 entries (1,300 found) to 8,979 (1,308 found, 29 table rows, one demoted start); seven
functions keep a dynamic x87 stack, as before. `TRANSLATION_FORMAT` is 4: a `JSRF_RECOMP_DIR` build takes only a
translation that passed the guard.

## The trap, before and after

`jsrf-native --deterministic --unpaced --renderer null --replacements none` over `route_m18.txt` from the M18 warm
userdata:

- the repository's translation (`a12967a`, format 1): exit code 6 just after frame 3,001,
  `recompiled code at 0x00100773: a switch target outside its table` (trap 2 comes later on this route; the M18 run
  reached it only with trap 1 patched privately, and the guard above names it);
- this branch's (format 4, 8,979 entries): exit code 0, `run-for elapsed` at 175 virtual seconds, past frame 10,201
  (the route ends at poll 9,020), in 42 s.

Both presets build warning-free with `-Xbe`, and every ctest passes: `win-x64-debug` 17 of 17, `win-x86-debug` 28 of
28, among them `integration_diff`, `integration_recomp` (the hybrid host's `--recompiled all` against the pristine hash
log, and `--ab recompiled`) and `integration_native`. `scripts/portable_check.sh` passes (GCC, Clang, FMA, scalar,
ARMv7 compile; AArch64 not installed).
