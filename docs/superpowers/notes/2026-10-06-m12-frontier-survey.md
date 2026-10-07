# M12 survey: the bottom-up frontier after M11

- **Date:** 2026-10-06
- **Program:** `/JSRF.XBOX` (`default.xbe`, NTSC-U, XDK 4134), base 0x00010000.
- **Starting point:** branch `m11` at d3e3eee (merged as PR #14). `game::replacements()` has 136 rows; 104 of them replace game functions (origin `game` in `symbols/functions.csv`).
- **Read-only.** Nothing in the repository or the Ghidra project was changed. Ghidra was queried with `decompile_function`, `get_xrefs_to`, `get_xrefs_from`, `get_function_callers` and one inline read-only script (`run_script_inline` saved it as `C:\Users\jaylo\ghidra_scripts\M12Probe.java`, outside the repository). jsrf.exe and the build were not run.
- **Method.** The XBE bytes were disassembled with capstone. Each function row was swept linearly from its entry to its end, and so was the code between rows. The scripts are in this scratchpad (`s12_*.py`). They track:
  - registers read before they are written;
  - the stack depth, followed across branches;
  - where a pointer came from (ECX at entry, a stack argument, a global, a field);
  - memory reads and writes by base;
  - x87 and SSE use, REP string instructions, `RET n`;
  - at each call, where ECX came from.

  Ghidra cross-checks are cited where used.
- **Marking.** **[V]** means verified: an instruction, a byte string or a Ghidra result is cited. **[I]** means inferred: a script heuristic, or a reading not checked instruction by instruction. All whole-population counts come from scripts and are **[I]** unless the line says otherwise. They were validated on hand-checked samples (§2.1 notes, §3).

## Addendum: the committed export (M12 plan Task 1)

`ExportSymbols.java` now writes `symbols/calls.csv` and `symbols/discovered_functions.csv` (spec M12-D1, D2). Two exports in a row were byte-identical. Facts from that export, which replace the estimates below where they differ:

- **Code and data by section.** Ghidra's XBE loader marks `.rdata`, `.data` and `DOLBY` executable, so block permissions cannot tell code from data. The export uses the section names: code is `.text`, `D3D`, `DSOUND`, `MMATRIX`, `XGRPH` and `XPP`; data is `.rdata` and `.data`. [V: block flags read with a Ghidra script]
- **calls.csv: 44,872 rows.**

  | Kind | Rows |
  |---|---|
  | call | 30,045 |
  | data | 7,925 |
  | vcall | 4,582 |
  | imm | 1,390 |
  | import | 580 |
  | indirect | 252 |
  | tail | 99 |

- **Discovered functions: 1,618 (318,904 bytes); 1,614 are game code and 4 are XDK.** The evidence is a data reference for 1,471 and an immediate operand for 147. There is no call evidence, because direct calls land on Ghidra's functions. The rule is stricter than §1.2's estimate of about 2,023: a candidate found only through data or an immediate must be 16-byte aligned, and one inside an earlier candidate's body is dropped as inner code.
- **Mechanical check of all 1,618 with capstone** (scratch `check_disc.py`): every body decodes to its end, and none overlaps a function. The endings:

  | Ending | Bodies | What it is |
  |---|---|---|
  | `RET` or `JMP`, then padding or the next entry | 1,509 | a clean end |
  | `RET`, then other bytes | 95 | MSVC's fillers (`mov edi,edi`, `lea ecx,[ecx]`) and the function's own switch table. For example 0x00020760's body ends at 0x000208E2; a `mov edi,edi` filler follows, then its jump table from 0x000208E4 (case addresses 0x000207C2, 0x00020814, ...) |
  | `JMP`, then fillers and a table | 3 | the same, after a jump |
  | `jmp [edx+0x18]` | 1 | a virtual tail call |
  | a call to 0x00147E4E | 6 | thread routines (0x00127F70, 0x0012F220, 0x0013B180-0x0013B2A0). That call never returns, and dead epilogue bytes follow it |
  | clipped at the next entry | 4 | |

- **30 starts checked by hand** (seed 12): 0x13F950, 0xCC5A0, 0x167E90, 0x150280, 0x168910, 0xDE390, 0x7D450, 0xE9E20, 0x20D70, 0xE6CA0, 0x1406A0, 0xCD4F0, 0x165F20, 0x11E420, 0x16F760, 0x1596B0, 0xC2630, 0x1532F0, 0x1DAA0, 0x168500, 0x15FFE0, 0x7D8E0, 0x10A750, 0xE3E00, 0x92E70, 0xDAB00, 0xAAFB0, 0x34830, 0x155D60, 0xA2620. Each is preceded by padding (`90`/`CC`) or a `RET`, and begins with a prologue, a method body or a thunk (0xCC5A0 is the 5-byte virtual thunk `mov eax,[ecx]; jmp [eax+0x24]`). None is a switch table or a tail chunk.
- **Two library functions labelled game**, now in `library_overrides.csv`: 0x0004A900 (the `free` thunk) and 0x00145571 (`QueryPerformanceFrequency`).
- **`decomp_frontier.py`** (whole program, M12-D3's rules):
  - the frontier has 1,415 functions;
  - 2,837 are closable, in 7 layers: 1,415, 766, 376, 166, 84, 29, 1;
  - in S1's window, 149 are closable: 101, 31, 11 and 6;
  - the game has 6,240 functions in all (1,327,265 bytes), and 104 are decompiled.

## Addendum: after S1 (M12 plan Tasks 3-7)

Facts the batches and the in-game checks established, which correct the survey where they differ:

- **Switch tables.** 0x00038B10 (type 8's is_loaded) was missing from both symbol files: 0x00038890's jump table and its padding precede it, and the boundary rule accepted only a `RET`, a `JMP` or padding. The rule now also accepts data Ghidra defined (spec M12-D2). The re-export found 95 more functions, 1,713 in all. All 95 were checked mechanically: 82 end with `RET` or `JMP` and padding or the next entry, and 13 with MSVC's filler and their own switch table.
- **The text printer's vtable is 0x001CA440**, not 0x001DA350 (group 3 in §3.2): its constructor 0x0003C150 stores 0x001CA440 (`game/src/text/README.md`).
- **Callers keep values in ECX and EDX across calls.** The game was built with whole-program optimization: 0x0003CA20 keeps its character code in EDX across its call to 0x0003C730 (which touches only EAX) and passes it to 0x0003C790, and 0x00043700's callers store CL and DL after the call. Every-call A/B found it (the original 0x0003CA20 calling the replaced 0x0003C730). Every row's entry now gives the caller back both registers (spec M12-D13).
- **S1 is closed.** The window holds 186 functions (`functions.csv` and `discovered_functions.csv`): 153 are decompiled with rows, and `decomp_frontier.py --window 0x00038000-0x00040540` reports one closable function left, 0x00038530, whose input arrives in EAX (spec M12-D12). The other 32 wait for virtual calls, the media loader's file I/O, or code outside S1 that is not closable yet; each area's README ("Not decompiled") lists them with their blockers.

## Summary

1. **The frontier is real but thin.** It has 859 functions and 100,065 bytes [V: `frontier_m12.txt` was recomputed from `callgraph.json` + `functions.csv` + `replacements.cpp` and matches exactly]. By count they are mostly small methods: 454 use ECX as `this`. 288 write no memory, 199 write only through `this`, and 23 are shorter than 5 bytes. Only 22 of the 859 are virtual-table slots. Most frontier methods are non-virtual helpers on embedded components, singletons and global objects.
2. **`functions.csv` misses about a third of the game's code.** This is the biggest finding.
   - [V, Ghidra script] .text holds 112,677 disassembled instructions (389,290 bytes) that belong to no function, and 9,861 of them are calls.
   - [I] 2,023 addresses in .text sit at a function boundary (16-aligned, after padding or a `RET`) and are pointed to from .rdata/.data. In total they cover about 393 KB. 922 of them are vtable slots.
   - [V] For example, 0x00033BA0 has a DATA xref from 0x001EC234, decodes as `MOV EAX,[ECX+0x1658]`, and has no function.

   As a result, 306 frontier functions are called from code Ghidra has no function for, and the progress metric's denominator (4,628 functions, 1,008,568 bytes) is short by about 2,000 functions and 393 KB.
3. **The classes.**
   - 350 vtables are stored at `[reg+0]` by code [I]. 203 of them have 16 slots and derive from one root task class: vtable 0x001C4390, constructor 0x00012100, destructor 0x00011000. Its two empty virtuals, 0x00011C90 (`C3`) and 0x00011C80 (`C2 04 00`), appear in 232 and 223 of the 350 vtables [V bytes; counts I].
   - The cleanest groups come from object identity: the object in ECX at the call site.
     - The global object 0x001EFFB0 (the game-progress object) has 45 frontier methods.
     - The task manager singleton `*(0x0022FCE0)` (0x8840 bytes) has 21.
     - The global object 0x002314B0 has 13.
     - The collision world, global object 0x0022FCE8, has 12.
4. **Three scopes of about 190–220 functions each.**
   - **S1: the progress object, title and talk-event file.** 0x038000–0x040540, 187 functions, 152 closable today with the M12 policies. Best reach by `new_game.txt` and the save scripts.
   - **S2: the task core and the collision world.** 0x011000–0x01DA20, 202 functions, 148 closable. Central to the game; needs the virtual-call registry for 46.
   - **S3: a family of task subclasses.** 0x0C0000–0x0C8000, 217 functions, 131 closable, 85 more with the registry. Reach unknown.
5. **The infrastructure M12 needs:**
   - a committed call-graph export and frontier tool;
   - function discovery;
   - a thiscall binding;
   - a padding-JMP rule for functions shorter than 5 bytes;
   - bindings for custom register conventions;
   - footprint templates;
   - an EH-frame policy (fs:[0]);
   - a time seam (QPC, RDTSC);
   - optionally, the address-to-function registry for virtual calls.

## 1. A reproducible frontier: `symbols/calls.csv`

### 1.1 What the scratch graph got wrong

- **Calls from orphan code are missing.** The graph sweeps only function rows. So the 9.4–9.9 thousand call sites in code with no function row are lost.
  - [V] Ghidra: 9,861 call instructions in .text lie outside every function.
  - [I] capstone: 9,423 direct call/jump sites, and 1,882 indirect ones, in the code between rows.
  - Example [V]: 0x00012930 is called only from 0x0005560D. That instruction lies past the end of `caseD_1` (0x00055590, 0x69 bytes) and belongs to no function.
- **Self-recursion blocks a function.** The frontier rule requires every callee to be decompiled, so a function that calls itself never qualifies. 10 functions would join the frontier [I]: 0x17670, 0x17860, 0x19770, 0x22840, 0x47D40, 0x47EA0, 0x60470, 0xB3E10, 0xB9C20, 0x1175E0.
- **Thunks to replaced functions do not count as done.**
  - 0x0004A900 is `JMP 0x0017C965` (crt `free`, replaced in M11) [V bytes E9 60 20 13 00]. It is labelled `game`, while its twin 0x0004A8F0 (malloc) is labelled `crt`.
  - With both thunks, `_ftol`, `floor`, `ceil` and the 64-bit helpers mapped (M11-D6), the first layer grows from 859 to 931 [I].
- **Data references are not edges.** Vtable slots and callback tables are invisible to the graph, so the frontier cannot tell a virtual method from dead code.

### 1.2 Proposed export

**What the export adds.** Add `exportCalls()` (and `exportCodeRefs()`) to `tools/ghidra/ExportSymbols.java`, beside `exportFunctions()`. Both write through the existing `writeCsv` (UTF-8, LF), and rows are sorted explicitly. One file covers both, with one row per site:

```
symbols/calls.csv   site,caller,target,kind,detail
```

| kind | Produced from | caller | target | detail |
|---|---|---|---|---|
| `call` | an instruction whose `getFlowType().isCall()` and not `isComputed()`: `getFlows()` | function containing the site, or empty | the flow target | `entry` if `getFunctionAt(target)` exists, else `inside` (the target is mid-function or in orphan code) |
| `tail` | `getFlowType().isJump()`, unconditional, not computed, whose target is outside the caller's body (`!caller.getBody().contains(target)`) | as above | target | `entry` / `inside` |
| `vcall` | a computed call whose operand is `[reg+disp]` (`ins.getOpObjects(0)` holds a `Register` and a `Scalar`) | as above | empty | the slot offset `disp` (e.g. `0x10`); this is the input the virtual-call registry needs |
| `indirect` | any other computed call (`call reg`, `call [abs]` outside the kernel thunk table) | as above | empty | empty |
| `import` | `call [thunk slot]` (the reference goes to `[thunkLo, thunkHi)`, as `callsKernel` already computes) | as above | thunk slot | ordinal |
| `data` | an aligned dword in a non-executable block whose value is an instruction start in an executable block: `Memory.getInt`, then `getInstructionAt(toAddr(v)) != null` | empty | the code address | `vtable` when code stores this run's first address at `[reg+0]`, else `table` |
| `imm` | an instruction operand `Scalar` equal to an instruction start (`push offset fn`, `mov [x], fn`), excluding call/jump flows | containing function or empty | code address | empty |

**Determinism (AGENTS: `symbols/*.csv` byte-identical across exports).**
- Collect into a `List`, then sort by `(site, kind, target)`. Never iterate a `HashMap` or `HashSet` into the output.
- Addresses go through `hex8`.
- No names in `calls.csv`, so a rename never changes it. Names stay in `functions.csv`.
- Use `Listing.getInstructions(AddressSet, true)` over the executable blocks only (`MemoryBlock.isExecute()`), and the data blocks in address order.
- Do not use `ReferenceManager` iteration for the `data` kind: its references depend on how Ghidra typed the data. The memory scan does not.

**Orphan code.** Before the export is trusted, give the code between rows its functions. There are two routes:
1. A one-off, reviewed Ghidra change, committed as `tools/ghidra/CreateMissingFunctions.java`. It calls `createFunction(addr, null)` at every `data`-kind target whose `detail` is `inside`/orphan and that sits after padding or a `RET`. This is about 2,023 entries [I]. Re-export after it. This modifies the Ghidra project, so the user decides.
2. Read-only: the export attributes each orphan instruction to the nearest preceding `data`/`call` target with `ghidra.app.util.PseudoDisassembler`, without creating anything.

Route 1 is simpler and also fixes `functions.csv`, `decomp_progress` and `xdk_coverage.md`.

**Consumer.** `tools/decomp_frontier.py` follows the pattern of `decomp_progress.py` and has a `tools/test_decomp_frontier.py` over synthetic CSVs.
- It reads `functions.csv`, `calls.csv` and `replacements.cpp`.
- It prints the frontier and the bottom-up layers, and names what blocks each blocked function: an indirect call, an fs: frame, an unmapped library callee, or a game callee not yet decompiled.
- Flags select the policies of §4.4:
  - `--mapped` lists the library helpers M11-D6 maps;
  - `--eh` drops fs:[0] frames;
  - `--registry` treats `vcall`/`indirect` as decompilable.
- Self-calls count as ready, and a `tail` to a done function counts as done.
- `validate_symbols.py` checks that every `call` target with detail `entry` is a `functions.csv` row.

### 1.3 How far bottom-up reaches (known functions only) [I]

| Policy | Layers (functions per layer) | Game functions closable | Bytes |
|---|---|---|---|
| Today's rule (no library callee, no indirect, no fs:) | 859, 615, 213, 72, 25, 7 | 1,895 of 4,628 | 258,113 of 1,008,568 |
| + M11-D6 helpers (malloc/free thunks, `_ftol`, `floor`, `ceil`, `strncpy`, `strstr`, `__alldiv` …) | 931, 648, 227, 77, 30, 7 | 2,024 | 305,816 |
| + C++ EH frames dropped (§4.4) | 932, 671, 281, 128, 47, 13, 1 | 2,177 | 323,449 |
| + indirect calls through a registry | 1,197, 950, 475, 268, 127, 122, 33, 16, 12 | 3,304 | 586,717 |

Context [I]:
- 861 known game functions make an indirect call (267,947 bytes).
- 614 have an EH frame. Every fs: access in game code is class `tib`, 2,019 sites [V: `symbols/fs_accesses.csv`].
- The library callees that block the most game functions are:
  - `_malloc` via 0x4A8F0: 377 functions;
  - `_ftol` 0x17C3E8: 101;
  - XAPI `CloseHandle` 0x145585 [V: `push [esp+4]; call [0x1C3F60]`, NtClose's thunk slot]: 34;
  - `_CxxThrowException` 0x17D5F9: 26;
  - XAPI `CreateFileA` 0x1455A3 [I: it calls NtCreateFile through slot 0x1C3F64]: 24.

## 2. What the frontier is made of (all 859, by script)

The full per-function table is the appendix. This section gives the totals.

### 2.1 Calling conventions (callee side, cross-checked against the callers) [I]

| Convention | Count | Binding |
|---|---|---|
| thiscall, `RET` (no stack arguments) | 199 | binds today as `JSRF_REPLACE_FASTCALL` of `f(Object* self)`: ECX is the first fastcall parameter, and nothing is popped |
| thiscall, `RET n` | 255 | needs `JSRF_REPLACE_METHOD` (a member function in the core) or a new thiscall binding (§4.4) |
| cdecl | 214 | `JSRF_REPLACE` |
| stdcall (`RET n`, no register inputs) | 141 | `JSRF_REPLACE_STDCALL` |
| fastcall (ECX and EDX read) | 26 (+2 that read only EDX: 0x13D940, 0x1869E0) | `JSRF_REPLACE_FASTCALL` |
| custom register convention (EAX, EBX, ESI, EDI or EBP read before written) | 22 | no binding exists; each needs a hand-written entry (§4.4) |

Notes:
- **How the rule works.** A register counts as an input when it is read before it is written in a linear sweep. Ignored:
  - `push` (saves);
  - zero idioms: `xor r,r`, `sub r,r`, `or r,-1`, `and r,0`;
  - alignment no-ops: `mov edi,edi`, `lea ebx,[ebx+0]`.

  thiscall vs fastcall: ECX read without EDX.
- **Caller-side cross-check [I].** Of the 441 thiscall functions that have direct callers, 408 (92%) have callers that load ECX in the instructions before the call at half or more of their sites. For cdecl functions with arguments, callers pop with `add esp,n`.
- **Hand checks [V].**
  - 0x16360: AABB overlap, `RET 8`, 2 stack arguments. stdcall, as classified (Ghidra's decompile prints no convention for it).
  - 0x15DCA0: EAX = count, EBX = source, EDI = destination, 1 stack argument, plain `RET`. Custom, as classified.
  - 0x1509D0: compares 3 dwords at ECX and at EAX. Custom.
  - 0x157960 and 0x145571: `RET 4`. stdcall.
  - 0x17940: thiscall, `RET 0x10` (Ghidra: `__thiscall`, 4 parameters).
  - 0x3A5C0: ECX only, `RET`. Ghidra shows `__fastcall(int)`, which is the same binding.
- **False positives.** The frontier's 22 custom functions look genuine: each reads EAX, EBX, ESI or EDI with `mov`, `add`, `cmp`, `shr` or `imul` before writing it. They are 0x27CD0, 0x2A9B0, 0x2AA10, 0x5D5C0, 0x5D650, 0x5D800, 0x5D880, 0x60BD0, 0xBA510, 0xBA620, 0xBA700, 0x13DBE0, 0x144210, 0x14DB40, 0x14E4F0, 0x14E540, 0x1509D0, 0x157E20, 0x157E80, 0x15B050, 0x15DC70 and 0x15DCA0. In the code between rows the rule misfires: on `sbb eax,eax`, on `xchg`, and on jump tables decoded as code (0x38000 is the tail of a switch table). Every custom function still needs a hand check.
- **Return values [I].** 787 write EAX. 10 leave a value in ST0 (the last x87 operation before `RET` does not pop). 62 return nothing detectable.

### 2.2 Sizes [I]

| Bytes | <5 | 5–15 | 16–31 | 32–63 | 64–127 | 128–255 | 256–511 | 512–1023 | ≥1024 |
|---|---|---|---|---|---|---|---|---|---|
| Functions | 23 | 122 | 116 | 194 | 189 | 125 | 52 | 32 | 6 |
| Bytes | 66 | 1,205 | 2,700 | 8,781 | 16,518 | 22,130 | 18,072 | 20,585 | 10,008 |

The largest are 0x4DB30 (3,280 bytes), 0x1379F0 (1,663), 0x15520 (1,659), 0x15D450 (1,277), 0x17220 (1,095) and 0x19C90 (1,034).

### 2.3 Functions under 5 bytes [V: bytes read from the XBE]

All 23 game functions shorter than 5 bytes are in the frontier. Each ends in `RET`, and 12–15 bytes of padding follow it up to the next 16-aligned entry:
- 22 of them are padded with `90` (NOP);
- 0x15FA20 is followed by MSVC's padding jump `EB 0B 8D A4 24 00 00 00 00 …`, which is never executed because it follows the `RET`.

So a 5-byte JMP fits in every case if the row's bytes include the padding (policy in §4.4).

| Address | Size | Bytes | Instructions | Call sites | Data refs | Note |
|---|---|---|---|---|---|---|
| 0x00011BD0 | 4 | 8B4124C3 | `mov eax,[ecx+0x24]; ret` | 120 | 0 | root-class getter |
| 0x00011C80 | 3 | C20400 | `ret 4` | 12 | 762 | root class empty virtual, also a no-op callback in tables |
| 0x00011C90 | 1 | C3 | `ret` | 20 | 1,750 | root class empty virtual / no-op callback |
| 0x000149D0 | 4 | 8B4104C3 | `mov eax,[ecx+4]; ret` | 11 | 0 | ICF-shared getter (called on 0x1EFFB0 and others) |
| 0x000149E0 | 4 | 8B4108C3 | `mov eax,[ecx+8]; ret` | 5 | 0 | |
| 0x00039C70 | 4 | FF4104C3 | `inc dword [ecx+4]; ret` | 2 | 0 | S1 |
| 0x00039CA0 | 4 | 8B410CC3 | `mov eax,[ecx+0xc]; ret` | 2 | 0 | S1 |
| 0x0003A900 | 4 | FF4110C3 | `inc dword [ecx+0x10]; ret` | 1 | 0 | S1 |
| 0x00043700 | 3 | 8B01C3 | `mov eax,[ecx]; ret` | 202 | 0 | |
| 0x0006A720 | 4 | 8B4110C3 | `mov eax,[ecx+0x10]; ret` | 1 | 0 | |
| 0x00093CE0 | 3 | 33C0C3 | `xor eax,eax; ret` | 1 | 144 | callback "return 0" |
| 0x00119C00 | 4 | 8B414CC3 | `mov eax,[ecx+0x4c]; ret` | 3 | 0 | |
| 0x00119C10 | 4 | 8B4154C3 | `mov eax,[ecx+0x54]; ret` | 1 | 0 | |
| 0x0011F7A0 | 4 | 8B4150C3 | `mov eax,[ecx+0x50]; ret` | 3 | 0 | |
| 0x00137920 | 4 | 8B4144C3 | `mov eax,[ecx+0x44]; ret` | 9 | 0 | |
| 0x00157F30 | 3 | C20C00 | `ret 0xc` | 1 | 2 | empty virtual |
| 0x0015FA20 | 3 | 0F31C3 | `rdtsc; ret` | 1 | 0 | host time: its only caller is the debug overlay 0x13A80 (Fps/Exec/Draw), whose words the lockstep hash excludes (M4b-D8). A decompiled version needs a time seam (§4.4) |
| 0x0018C9D0, 0x0018C9E0, 0x0018C9F0, 0x0018CA00, 0x0018CA90, 0x0018CAD0 | 1 each | C3 | `ret` | 0 | 0 | trivial atexit destructors (§2.7) |

### 2.4 Shapes [I]

| Shape | Count | Examples |
|---|---|---|
| straight-line code that writes memory | 158 | 0x11CA0, 0x126D0 |
| x87 float math (no SSE) | 146 | 0x15520, 0x16360 |
| straight-line code that only reads | 93 | 0x128C0, 0x14C60 |
| loop over an array or table | 93 | 0x128E0, 0x12A20 |
| inlined `rep movs`/`rep stos` (struct copy or clear) | 86 | 0x19800, 0x3A690 |
| setter (≤5 instructions, writes a field or global) | 65 | 0x12750, 0x127B0 |
| getter (≤3 instructions) | 48 | 0x11BD0, 0x127E0 |
| linked-list walk (`p = p->next`) | 46 | 0x11B60, 0x17940 |
| SSE math | 38 | 0x14DA30, 0x153180 |
| calls decompiled functions (math/matrix/heap) | 26 | 0x15480, 0x24390 |
| constructor/destructor (stores a vtable at `[reg]`) | 20 | 0x11000, 0x3E690 |
| atexit destructor of a global (0x18C940–0x18CB20) | 15 | 0x18C940 |
| empty (`ret`, `ret n`) | 9 | 0x11C80, 0x11C90 |
| return a constant | 7 | 0x33800, 0x93CE0 |
| x87 transcendental or SSE estimate | 7 | 0x156120, 0x186AB0 |
| wrapper (tail-jumps to a decompiled function) | 2 | 0x243B0, 0x4A900 |

**Exact templates [I].** After masking constants, 663 distinct instruction sequences remain. 85 of them are shared by two or more functions, which covers 281 of the 859. The largest:

| Functions | Template | Examples |
|---|---|---|
| 19 | `mov eax,[ecx+N]; ret` | 0x11BD0, 0x129F0, 0x149D0 |
| 19 | `mov eax,[esp+4]; mov [ecx+N],eax; ret 4` | 0x127B0, 0x129C0, 0x23A90 |
| 16 | `mov [N],N; ret` | 15 atexit destructors, 0x13C450, 0x14D9C0 |
| 15 | `mov eax,[esp+4]; mov eax,[eax+N]; ret` | cdecl `arg->field`; 0x13FD30… |
| 8 | `mov [ecx],N; ret` | vtable reset |
| 7 | `ret` | |
| 6 | `mov [ecx+N],imm; ret` | |
| 5 | two-argument cdecl setter | |
| 4 each | several 4-function families | 0x126D0/0x126F0/0x12710/0x12730; 0x39E10…; 0xDDB30… |

### 2.5 Memory: globals, `this` and pointers [I]

**What each function writes:**

| Writes | Count |
|---|---|
| no memory (stack only) | 288 |
| through `this` only | 199 |
| through a stack-argument pointer only | 112 |
| .data/.bss globals only | 36 |
| mixed or other | 224 |

The mixed group includes:
- `this` and a pointer loaded from `this`;
- an argument pointer with `rep movs`/`stos`;
- writes whose base the sweep could not trace: 45.

Totals: 268 functions write through `this`, and 55 write .data/.bss globals.

**Globals read.** 224 functions read globals. The most-read are .rdata float constants [V values]:

| Address | Value | Readers |
|---|---|---|
| 0x1C43D0 | 0.0f | 58 |
| 0x1C4558 | 2³² | 21: the `fild` + add-2³² idiom for `(float)uint32` |
| 0x1C4578 | 1.0f | 19 |
| 0x1CD040 | 1.3888889f | 12 |
| 0x1CA5A4 | 1.5f | 10 |
| 0x1C4550 | 0.5f | 8 |

Written globals are spread out: no .data address is written by more than 2 frontier functions.

**Where ECX comes from at the call sites of the 471 functions that use ECX as a pointer:**

| Dominant source | Functions |
|---|---|
| a fixed global object (`mov ecx, 0x00xxxxxx` in .data) | 111 |
| the caller's own `this` | 94 |
| a singleton pointer (`mov ecx,[global]`) | 23 |
| a stack argument | 19 |
| not traced (typically a call's return value) | 179 |
| other | 45 |

**A/B already covers the globals [V].** A/B snapshots 0x1EB760–0x27E074 (`host/patch/ab_harness.cpp:318-321`, `kGameGlobalsBegin`/`End`). So a method on a global object in .data needs no footprint for its writes to that object, only `footprints::nothing` for the `this` pointer. That applies to 0x1EFFB0, 0x2314B0, 0x22FCE8's own fields, 0x1EB938, 0x251F78 and others.

### 2.6 Floating point, string instructions, CRT [I]

**Floating point:**
- 159 functions use x87 and 45 use SSE; 2 use both.
- **x87 compares.** 97 compare through `fnstsw ax; test ah,…`, which M10-D4's mapping covers.
- **Transcendentals.** One function only: 0x186AB0 (`fyl2x`, `f2xm1`, `frndint`, `fscale`: a pow/exp sequence). It would need an x87 seam (M10-D2).
- **Estimates.** 6 functions use `rcpss`/`rsqrtss`: 0x156120, 0x15AC40, 0x15D100, 0x186A30, 0x186A90, 0x186AD0. They use `game::reciprocal_estimate` (M10-D1).
- **Integer conversions.** 29 use `fild`, 4 `cvtsi2ss`, 1 `cvtss2si`, 1 `cvttss2si`. None uses `fistp`, because the `_ftol` callers are excluded by construction.

**Inlined memset/memcpy.** 86 functions use REP string instructions: 61 `rep movsd`, 56 `rep stosd`, 6 `rep movsb`, 4 `rep stosb`, 1 `repe cmpsd`. These are inlined struct copies and clears, exact as `std::memcpy`/`std::memset` on guest bytes.

**Other idioms.** 22 functions jump through a switch table placed after the function; 27 divide integers.

**CRT helpers.** No frontier function calls one, by construction. 4 call a replaced allocator function directly: 0x145A5D VirtualFree, from 0x157960 and others.

**Library code labelled `game` [V unless noted]:**
- 0x00145571 is XAPI's `QueryPerformanceFrequency`: it writes 0x2BB5C755 (733,333,333) and returns 1.
- 0x0004A900 is the `free` jump thunk.
- 0x00145210 (815 bytes, just before QPC) is undetermined.
- 0x186950–0x186AD0 (6 SSE colour/maths helpers directly after the XDK row 0x18694A) are possibly D3DX/XGRAPHICS math [I, unverified].

Check these before decompiling them as game code, and add them to `library_overrides.csv` if they are library code.

### 2.7 Who calls the frontier [I]

- 809 of the 859 have direct call sites once orphan code is included, and 306 are called from orphan code.
- 50 have no direct call site:
  - 21 are the atexit destructors at 0x18C940–0x18CB20;
  - the other 29 are reached only through data: vtable slots and callback tables.
  - [V] The static initialisers in the orphan block at 0x186B9F (16,673 bytes) do `push 0x18C940; call 0x17C53D; pop ecx; ret` (`atexit`).
  - [V] The constructors are called right beside them: 0x18AD00 `mov ecx, 0x22FCE8; call 0x16040`.
  - The destructors run only at `exit`, which the game never reaches on Xbox [I]. No script can reach them, so unit tests alone verify them.

## 3. Object layouts and classes

### 3.1 The vtable census [I]

- 350 runs of code pointers in .rdata/.data are stored at `[reg+0]` by code.
- Slot counts: 203 with 16 slots, 29 with 1, 21 with 20, 13 with 9, 13 with 5, 11 with 19, 11 with 6, the rest varied. The largest are 121 slots (0x1E0F00) and 77 (0x1CE1C8).
- Each vtable's own slot functions and constructors lie close together: median span 0x798 bytes, 90th percentile 0x2D70. So a class is a contiguous address window, the trace of one `.cpp`.
- For 148 vtables a `malloc(N)` sits just before a call to a writer. These sizes are unverified: a writer can be a base constructor called for several classes.

**The root class [V].**
- vtable 0x001C4390: slot 0 is 0x11CE0 (deleting destructor: calls 0x11000, then `free` if bit 0 of the argument is set); the other 15 slots are the empty virtuals 0x11C80/0x11C90.
- Constructor 0x00012100 (thiscall, `RET 0xC`). It:
  - stores the vtable;
  - calls 0x12870 on the manager `*(0x22FCE0)`;
  - zeroes +0x24, +0x28, +0x2C, +0x30;
  - stores +4 and +8 from its arguments, +0xC = 1, +0x14 = 0;
  - increments the manager's count at +0x87E8.
- Destructor 0x00011000. It:
  - resets the vtable;
  - unlinks the object from the doubly linked list at +0x2C/+0x30;
  - decrements `*(0x22FCE0)+0x87E8`.
- The manager is the 0x8840-byte object M4b-D8 hashes as `game_object`. Its game tick is at +0x87E0 [V: spec M4b-D8]. Its vtable is 0x1C4458; its constructor 0x00012210 runs after `malloc(0x8840)` [I], and its destructor is 0x00012390.

**Identical COMDAT folding [V by example].** The linker merged identical small functions. So a 4-byte getter such as 0x149D0 (`mov eax,[ecx+4]; ret`) serves several unrelated classes: it is called with ECX = 0x1EFFB0 and from elsewhere. Name and test such functions by shape, not by class.

### 3.2 The ten largest groups of frontier `this` functions

Groups 1, 2, 5 and 7 are exact [V by construction]: every caller loads ECX with the object's address (`mov ecx, imm`) or with the pointer stored at the global (`mov ecx,[global]`). The vtable groups are inferred from which class's methods call the function [I], and are noisier:
- group 3's extent of 0x4B134 comes from one function that indexes past the object;
- its "malloc 0x130" comes from a writer of a different class.

Field lists show offset:size and r/w, aggregated over that group's frontier functions only.

| # | Object / class | Evidence | vtable | Constructor / destructor | Object size | Frontier `this` functions | Fields the frontier touches (offset:size, r/w) |
|---|---|---|---|---|---|---|---|
| 1 | global object 0x001effb0 | verified: callers load ECX with the address | 0x001CA3D8 | 0x0003AED0 / 0x0018C9A0 | extent >= 0x700C | 45: 149D0 39C70 39C80 39C90 39CA0 39CF0 39D10 39E40 39E80 39EB0 39EF0 39F40 39F60 39FD0 3A2B0 3A340 3A3A0 3A400 3A4A0 3A4C0 3A4E0 3A4F0 3A500 3A510 3A580 3A5C0 3A690 3A750 3A780 3A7B0 3A7F0 3A820 3A840 3A870 3A8C0 3AB60 3AE00 3AE20 3AEA0 3B3C0 3B680 3B6A0 3B6F0 3B790 3B7E0 | +4:4rw +8:4w +C:4rw +10:4rw +14:4rw +98:4w +F8:4r +FC:4r +100:4r +104:4r +108:4r +10C:4r +110:4r +114:4r +118:4rw +11C:4w +120:4w +124:4w +128:4w +12C:4w +130:4w +134:4w +2978:4rw +297C:4rw +2980:4rw +29F8:4rw +2A1C:4r +2A9C:4w ... (63 fields) |
| 2 | singleton *(0x0022fce0) | verified: callers load ECX with the pointer at that global | 0x001C4458 | 0x00012210 / 0x00012390 | extent >= 0x87B4 | 21: 126D0 126F0 12710 12730 12750 12760 127B0 127C0 127E0 12870 12890 128C0 12910 12930 129B0 129C0 129D0 129F0 12A00 12A20 12AC0 | +20:4w +38:4w +3C:4w +50:4w +54:4w +58:4w +5C:4w +60:4w +64:4w +68:4w +6C:4w +70:4w +74:4w +78:4w +94:4w +7FAC:4rw +7FB0:4rw +7FB4:4w +83B0:4r +83B4:4w +87B0:4r |
| 3 | vtable 0x001da350 | inferred: callers are this vtable's methods or constructors | 0x001DA350 | 0x00127E60, 0x00128FD0 | extent >= 0x4B134 (malloc 0x130 before a writer, unverified) | 18: 24540 3C8D0 122240 122B30 122E20 123410 123B50 123BE0 127060 127070 12BDF0 12CB40 12DEA0 1302B0 130780 1308B0 1308D0 130BA0 | +A8:4r +AC:4r +B0:4r +B4:4r +B8:4w +C0:4w +1DC:4r +210:4w +228:4r +230:4r +438:4r +43C:4r +8A4:4w +8A8:4w +8AC:4w +8B0:4w +B50:4w +B54:4w +B58:4w +B74:4r +B7C:4r +B80:4rw +B84:4r +B88:4r +B94:4rw +B98:4rw +BC0:4rw +BC4:4r ... (62 fields) |
| 4 | vtable 0x001ccff8 | inferred: callers are this vtable's methods or constructors | 0x001CCFF8 | 0x0007E830, 0x00084200 | extent >= 0x1178 | 15: 7F9B0 7FCC0 7FDA0 98090 9CFF0 A0120 A0150 A01A0 A01F0 A4C30 A6340 FA7D0 FB5B0 109FA0 10A040 | +6C:4rw +74:4r +7C:4w +80:4rw +8C:4w +90:4w +94:4w +98:4w +A0:4w +B8:4r +BC:4r +1C8:4r +1CC:4r +1D0:4r +1D4:4r +1D8:4w +1E0:4w +8B4:4w +8B8:4w +C90:4r +C94:4r +CD4:4r +E70:4r +F8C:4rw +F98:4r +FEC:4r +FF0:4r +FF4:4r ... (63 fields) |
| 5 | global object 0x002314b0 | verified: callers load ECX with the address | none | 0x0003E690 / 0x0018C9B0 | extent >= 0x820 | 13: 3E690 3E6F0 3E720 3E750 3E760 3E7A0 3E830 3E870 3E8B0 3E9A0 3F410 3F450 3F490 | +0:4w +4:4w +8:4w +408:4w +808:4rw +80C:4w +810:4w +814:4w +818:4w +81C:4rw |
| 6 | vtable 0x001c4ba8 | inferred: callers are this vtable's methods or constructors | 0x001C4BA8 | 0x0001E540, 0x00022990 | extent >= 0x1108 | 13: 1EAA0 1EBE0 1ED60 1F750 23A30 23A60 23A90 23AA0 23AB0 23AC0 23AD0 23B90 7FFB0 | +A4:4w +A8:4w +AC:4r +B0:4r +B4:4r +B8:4r +BC:4r +C0:4r +C4:4r +C8:4r +CC:4w +D0:4w +D4:4w +D8:4w +DC:4rw +E0:4rw +E4:4w +E8:4w +EC:4w +F0:4w +F4:4w +10F4:4w +10F8:4w +10FC:4w +1100:4w +1104:4w |
| 7 | global object 0x0022fce8 | verified: callers load ECX with the address | none | 0x00016040 / 0x0018C950 | extent >= 0x70 | 12: 161B0 16200 16220 16240 16260 162A0 162E0 16320 17940 179B0 179E0 1B4C0 | +0:4rw +4:4rw +8:4rw +C:4rw +10:4w +14:4w +18:4w +1C:4w +20:4rw +24:4rw +28:4rw +2C:4w +30:4w +34:4w +60:4w +64:4w +68:4w +6C:4w |
| 8 | vtable 0x001e0f00 | inferred: callers are this vtable's methods or constructors | 0x001E0F00 | 0x0014CDB0, 0x0014CF80, 0x0014CFB0 | extent >= 0xA0 (malloc 0xE4 before a writer, unverified) | 9: 14E730 1509D0 153A90 153B70 153D00 154250 154C20 186950 186A30 | +0:4rw +4:4rw +8:4rw +C:4rw +10:4rw +14:4w +18:4rw +1C:4rw +20:4rw +24:4rw +2C:4rw +30:4rw +34:4rw +38:4rw +40:4r +44:4r +48:4r +50:4r +54:4r +60:4r +64:4r +98:4r +9C:4r |
| 9 | vtable 0x001cb0f8 | inferred: callers are this vtable's methods or constructors | 0x001CB0F8 | 0x00067980, 0x00067B60 | extent >= 0x68C | 8: 676A0 67730 67860 685E0 686D0 687D0 688B0 11ED70 | +80:4w +A4:4r +A8:4r +33C:4r +344:4r +678:4r +688:4w |
| 10 | vtable 0x001e1498 | inferred: callers are this vtable's methods or constructors | 0x001E1498 | 0x00158490 | extent >= 0x24 | 8: 157E20 157E80 15AAC0 15AAF0 15AB50 15ABF0 15AC40 186AD0 | +0:2/4rw +2:2rw +4:2/4rw +6:2r +8:4rw +C:4w +10:4/16rw +14:4rw +18:4rw +1C:4w +20:4w |

What each verified group is. [V] where a Ghidra decompile was read in full: 0x3AED0, 0x3A5C0, 0x16040, 0x17940, 0x16360, 0x194B0. Everything else here comes from the scripts [I].

- **0x001EFFB0: the game-progress object, 0x700C bytes or more.** Constructor 0x3AED0 (called from the static initialisers) clears 0xD42 dwords, sets +0x14 = 0x46, and builds bitsets at +0xD8/+0xF8/+0x118 from the index tables at 0x1EFD78/0x1EFDC8. It also sets defaults at +0x2978 (0.85f), +0x297C (1.0f), +0x2980 (1) and +0x29F8 (0x1E), and clears the 1,024-bit set at +0x2A1C. It fills a table near +0x2AA1 with the values 198,000 + k·3,600: Ghidra shows them as addresses `LAB_00030570 + k*0xE10`, but in 1/60 s they read as 55:00, 56:00 … default record times [I]. 0x3A5C0 counts the set bits of +0x2A1C. Reading: unlocks, collectibles and records, the state a save file holds [I].
   - vtable 0x1CA3D8 (1 slot, 0x3B7C0); atexit destructor 0x18C9A0 [V].
   - 64 distinct functions are called on it, all in 0x149D0 and 0x39C70–0x3B7E0 [I].
- **`*(0x0022FCE0)`: the task manager.**
   - Its frontier functions (0x126D0–0x12AC0) set the manager's flags and lists at +0x20…+0x78 and +0x7FAC…+0x87B4.
   - 0x126D0/0x126F0/0x12710/0x12730 are one template: `[ecx+N] = arg ? K1 : K2`.
- **0x002314B0.** Constructor 0x3E690; atexit destructor 0x18C9B0, which resets the vtable to 0x1CA508. 18 functions are called on it (0x3E690–0x3F490). Fields +0, +4, +8, +0x408, +0x808–+0x81C: two 0x400-byte buffers and a header [I].
- **0x0022FCE8: the collision world.**
   - Constructor 0x16040 (called from static initialiser 0x18AD00 [V]) mallocs 9 pools: 0x60AE0, 0x960, 0x2D1E0, 0x12C0, 0xCE40, 0x4B00, 0x13560, 24,000 and 60,000 bytes, at +0x48…+0x7C.
   - It initialises two 256-bucket hash tables, at +0x84 and +0x890, each with a self-referencing tail array 0x400 bytes on (+0x484, +0xC90).
   - 0x17940 looks up a record by `id & 0xFF`, chained at +0x64, and appends up to 4 contacts of 0x14 bytes. 0x16360 is an AABB overlap test. 0x194B0 picks the nearest of two hit arrays (strides 0x58 and 0x84).
   - 39 functions are called on it (0x16040–0x1D950).
- **0x001EB938.** vtable 0x1C4540 (1 slot, 0x14E80); atexit destructor 0x18C900. 15 functions in 0x14960–0x14E20.

## 4. Candidate M12 scopes

### 4.1 Overview [I]

The counts include the functions `functions.csv` misses (marked `*` in the lists): data-referenced entries at a function boundary. Switch tables and tail chunks between rows are excluded. "Closable" means the policies of §4.4 without the registry: M11-D6 helpers mapped and EH frames dropped. It is the union of bottom-up layers 1–6 within the whole program, not just the scope.

| | S1 Progress, title and talk events | S2 Task core and collision world | S3 Task-subclass family |
|---|---|---|---|
| Window | 0x038000–0x040540 | 0x011000–0x01DA20 | 0x0C0000–0x0C8000 |
| Functions | 187 (158 known + 29 missing from `functions.csv`) | 202 (199 known + 3) | 217 (151 known + 66) |
| Bytes | ~32 KB | ~50 KB | ~32 KB |
| In today's frontier | 81 | 75 | 34 |
| Closable with the M12 policies | 152 (layers 1–4) | 148 (layers 1–6) | 131 (layers 1–5) |
| + with the virtual-call registry | +22 | +46 | +85 |
| Blocked | 13: they wait on the media loader 0x25400/0x25DD0 (`D:\Media\…`), 0x6E1C0/0x6E7B0/0x6EB20, 0x145CCB (19 bytes in XAPI's range), or `_atol` 0x17C6EB | 8: 0x123E0 and 0x13930 call QPC 0x145560; 0x12770 (references `Z:\Media\Cache\JSRF_FATAL.ERR`) calls XAPI `CreateFileA` 0x1455A3 and `CloseHandle` 0x145585; the manager's constructor 0x12210, the debug overlay 0x13A80 (calls the RDTSC function 0x15FA20) and 0x12AE0/0x12C10/0x13F80 wait on them or on game code outside the window | 1 (0xC04D0: `OutputDebugStringA`) |
| x87 functions | 28 | 42 (the collision code; one function of 5,920 bytes with 206 x87 instructions) | 73 |
| EH frames (fs:[0]) | 14 | 6 | 29 |
| Under 5 bytes | 3 | 5 | 0 |
| Custom register conventions | 1: 0x38530 takes EAX. The script's 3 other hits are false positives: `sbb eax,eax` at 0x39740/0x39760, and 0x39410's switch table decoded as code | 0 | 0 |
| `malloc`/`free` callers | 13 | 15 | 11 |
| Classes | progress object 0x1EFFB0 (64 functions), object 0x2314B0 (18), vtables 0x1CA168, 0x1CA3D8, 0x1CA3E8, 0x1CA440, 0x1CA490, 0x1CA4C8, 0x1CA508, 0x1CA510, 0x1CA558 | root task class 0x1C4390, 0x1C43D8, 0x1C4418, task manager 0x1C4458 (0x8840 bytes), 0x1C4480, 0x1C4500, 0x1EB938 / 0x1C4540, 0x1C4544, 0x1C454C, collision world 0x22FCE8 | about 25 task subclasses (vtables 0x1CDC18–0x1CE1C8), e.g. the object-list spawner 0xC3860, which parses 0x14-byte records and news children of 0xCC/0xD0 bytes |

### 4.2 Why each scope is coherent

- **S1** is one source-file run.
  - It holds the progress object's whole method set (all 64 functions called on 0x1EFFB0 except the folded getter 0x149D0) and the title loaders (`A:\Media\Title\%s.dat`, `playdemo%02d.dat` at 0x39410/0x39850).
  - It also holds the talk-event loader (`D:\Media\Event\TalkEvent\TalkCam.bin` at 0x38890) and the 0x2314B0 object.
  - Its objects are globals, so most rows need no real footprint.
- **S2** is the object system's core.
  - It holds the root class and the manager, plus the collision world, which the manager's neighbour file builds at boot.
  - After S2, every task subclass can call its base constructor and destructor (0x12100 and 0x11000, which 199 functions call) as decompiled code.
- **S3** is a family of complete task subclasses in one window. Its blocker is almost entirely the registry (85 functions), so it is the natural proving ground if M12 builds the registry.

### 4.3 Reach by the scripts (static estimate; no run was made)

There is no per-function coverage data in the repository. What can be said statically:
- **S1.** The progress constructor 0x3AED0 runs at boot: it is called from the static initialisers [V].
  - `new_game.txt` reaches the title menu, New Game, and the GG's Garage talk text [V: the script's comments]. That should run the title loaders and the talk-event code [I].
  - The save scripts write the save file. The progress object is what a save holds, which should reach its accessors [I].
  - S1 is the best covered of the three.
- **S2.** The task manager runs every frame: its object is the hashed `game_object`, and the lockstep tick is read from it [V: spec M4b-D8]. The base constructor and destructor run whenever a task is created or deleted [I].
  - The collision world is constructed at boot [V: 0x18AD00]. Its queries run when a character moves or touches geometry. Whether the scripts' garage segment exercises them is unknown.
- **S3.** Unknown.

A measurement step should come first: count, under the three scripts, how often each scope function's entry is hit.
- Option 1: a temporary `--coverage <list>` that relocates each entry's whole-instruction prologue into a trampoline. `xdk.csv`'s prologue rule already takes whole instructions for that reason.
- Option 2: after implementing, rely on the A/B counts and list the functions no script reaches, as `game/src/matrix/README.md` does.

### 4.4 Infrastructure M12 needs

| Item | Needed by | Proposal |
|---|---|---|
| `calls.csv` + `decomp_frontier.py` (§1.2) | all | the committed, reproducible frontier, with policies as flags |
| Function discovery (§1.2) | all; S1 has 29 missing functions, S3 has 66 | create functions at the ~2,023 data-referenced entries (reviewed Ghidra change) and re-export. `decomp_progress`'s denominator grows by about 2,000 functions and 393 KB |
| A thiscall binding | 255 frontier functions (`RET n`) | `JSRF_REPLACE_THISCALL(addr, f, bytes)` for a portable `f(Object* self, args…)`. The entry is `static R __fastcall entry(Object* self, uint32_t /*edx, unused*/, A… a)`, because MSVC fastcall with a dummy EDX parameter has thiscall's stack layout and callee cleanup. Alternative: member functions of Xbox-layout structs with the existing `JSRF_REPLACE_METHOD` (`this` is a host pointer; the hybrid's xmem base is 0 [V: `libs/xmem/include/xmem/guest.h`]) |
| Bindings for custom register conventions | 22 frontier functions (each still to be hand-checked), e.g. 0x15DCA0 (EAX, EBX, EDI), 0x5D5C0 (EAX, ESI, EDI); in the scopes only S1's 0x38530 | a naked `__declspec(naked)` thunk per register signature in `game/hybrid`, which moves the registers into a cdecl call. A/B needs the same signature in `call_regs` |
| Patching functions under 5 bytes | 23 (S1: 3, S2: 5) | the row's bytes include the alignment padding up to 5 bytes, e.g. `C390909090` for 0x11C90. The host checks the padding is `90`/`CC` or MSVC's `EB xx` padding jump. Safe because the padding is never executed and no reference targets it [V: all 23 have ≥12 padding bytes]. Unlike M11's bit scan, these cannot be inlined, because most are reached through vtables and callback tables (0x11C90: 1,750 data references) |
| Footprint templates | 199 `this`-only and 112 argument-only writers | `footprints::bytes_at_ecx<Offset, Size>`, `bytes_at_argument<Index, Offset, Size>`, `game_object` (the 0x8840 bytes at `*(0x22FCE0)`, as M4b-D8 defines them), `nothing` for global-object methods (§2.5). Collision rows need footprints that read the pool pointers at +0x48…+0x7C |
| EH-frame policy (fs:[0]) | 614 game functions, S1: 14, S2: 6, S3: 29 | decompiled code does not register the C++ EH frame (`push -1; push handler; mov fs:[0],esp`) nor keep its state counter. That is exact unless an exception unwinds through it. The game throws only through `_CxxThrowException` (29 sites, std::string range errors and similar, per the CRT survey). A throw that would cross a decompiled frame calls `game::unreachable`. Needs a ruling in the spec |
| Time seam | S2 (QPC 0x145560 from 0x123E0 and 0x13930); 0x15FA20 `rdtsc` | `game::kernel::Services` gains `query_performance_counter` / `frequency` (xapi's 733,333,333 Hz replacement) and `cycle_counter`. In deterministic mode the counter comes from the virtual clock (AGENTS lockstep rule) |
| File-I/O seam | S2's 0x12770 (`CreateFileA`/`CloseHandle`); the 13 blocked S1 loaders, if the media loader 0x25400/0x25DD0 joins the scope | XAPI's CreateFile/ReadFile run natively today; the core needs kernel services for them |
| Virtual-call registry | +22 / +46 / +85 functions; 1,127 game-wide (§1.3) | `game::call_guest_function(address, convention, args…)`: a table from guest code address to decompiled function, with a hybrid fallback that `game_hybrid` installs (`xkrnl::call_guest_regs` to the original), as `install_exact_x87`/`install_kernel_services` do. `calls.csv`'s `vcall` slot offsets size it |
| M11-D6 additions | S1 | `_atol` (0x17C6EB/0x17C743) |

### 4.5 Recommendation

- Run M12 as S1 plus the infrastructure rows that S1 needs:
  - `calls.csv`, function discovery, the frontier tool;
  - the thiscall binding and padding JMP;
  - footprint templates, the EH policy, `_atol`.
- S1 has the best script coverage and the cheapest verification: its objects are in the globals A/B already snapshots. It also exercises every new binding.
- Take S2 next, together with the registry and the time seam, because its blockers are exactly those.
- S3 is the registry's proving ground and suits a later milestone.

## 5. Throughput: shared shapes [I]

| Shape | Frontier functions | Shared helper / pattern | Expected cost |
|---|---|---|---|
| Getters, setters, return-constant, empty, vtable resets, atexit destructors | 48 + 65 + 7 + 9 + 8 + 15 ≈ 150 (85 exact templates cover 281 functions in all) | one table-driven unit test per template, e.g. `{function, offset, size}` rows over a `GuestMemory` object. Footprint templates (§4.4). A `tools/row_bytes.py <address>` that prints the row's byte string: the original's bytes to the first byte no other row shares, at least 5, and with padding for the 23 short ones | minutes each |
| Constructors and destructors that store a vtable | 20 (+ the root class's, which 199 functions call) | a `VtableObject` helper that stores the guest vtable address; destructors share the root's unlink | 10–20 min |
| Linked-list walks | 46 | `game::guest_list::find(head, next_offset, predicate)` | 15 min |
| Hash buckets (`id & 0xFF` → chain at +0x64) | 11 | one helper for the collision world's tables | 15 min |
| Struct copies and clears (`rep movsd`/`stosd`) | 86 | `std::memcpy`/`std::memset` on `xmem::host` bytes (M11-D6); the footprint is the destination range | 10–20 min |
| x87 compares (`fnstsw ax; test ah,0x41/0x05/0x01; je/jne/jp/jnp`) | 97 | add the `test ah` mask → C++ predicate table to AGENTS beside M10-D4 | per compare, mechanical |
| `(float)uint32` via `fild` + 2³² (0x1C4558) | 21 | `game::uint32_to_double` (exact; the result is then stored as float) | minutes |
| Switch tables | 22 | C++ `switch`; nothing special | — |
| Larger x87 or SSE bodies | ~100 of the 159/45 | none beyond M10's seams; the 5,920-byte collision routine 0x1BE50 alone is a day | 30–60+ min each |

Rule of thumb for planning [I]:
- about 150 functions at a few minutes each;
- about 300 at 15–30 minutes;
- about 150 x87/SSE-heavy ones at 30–60 minutes or more;
- a handful of monsters over 1 KB.

## Appendix A. Scope function lists [I]

The lists come from the region graph. `*` marks a function `functions.csv` misses; `^` marks a function in today's frontier. Layers are bottom-up under the §4.4 policies, without the registry.

#### S1 function list (187 functions; `*` = not in functions.csv, `^` = in the M12 frontier)

- **Layer 1 (closable now)** (97): 38530 38860^ 38B10* 38B50* 38DA0* 38DC0* 38DD0* 38E90* 38EB0* 38ED0* 38EE0* 39740* 39760* 39770* 39920 39A10 39B50^ 39BE0^ 39C70^ 39C80^ 39C90^ 39CA0^ 39CF0^ 39D10^ 39E10^ 39E40^ 39E80^ 39EB0^ 39EF0^ 39F40^ 39F60^ 39FD0^ 3A0A0^ 3A130^ 3A2B0^ 3A2F0^ 3A340^ 3A3A0^ 3A400^ 3A4A0^ 3A4C0^ 3A4E0^ 3A4F0^ 3A500^ 3A510^ 3A520^ 3A550^ 3A580^ 3A5C0^ 3A690^ 3A750^ 3A780^ 3A7B0^ 3A7F0^ 3A820^ 3A840^ 3A870^ 3A890^ 3A8C0^ 3A900^ 3A910^ 3A920^ 3AB60^ 3AE00^ 3AE20^ 3AEA0^ 3B3C0^ 3B680^ 3B6A0^ 3B6F0^ 3B790^ 3B7E0^ 3BD80^ 3C730^ 3C790^ 3C830^ 3C860^ 3C8D0^ 3E430^ 3E440^ 3E450^ 3E690^ 3E6F0^ 3E720^ 3E750^ 3E760^ 3E7A0^ 3E830^ 3E870^ 3E8B0^ 3E9A0^ 3EBC0^ 3EE20^ 3F410^ 3F450^ 3F490^ 3F7E4*
- **Layer 2 (closable now)** (37): 38460* 38B90* 38F10 399C0 39A40 39A80 39B30* 39CB0 39D40 39D80 39DB0 39DE0 3B7C0* 3BBA0* 3BC80 3BE90 3BEC0 3BF00 3BF40 3BF90 3BFB0 3BFE0 3C010 3CA20 3CBC0 3D2D0 3D370 3D790 3E420 3E930 3E9C0 3EA80 3ED40 3EDA0 3EE70* 3F280 3FEC0*
- **Layer 3 (closable now)** (11): 3AED0 3BB10 3BE60 3D650 3D680 3E640 3EDF0 3EE90 3F3D0 3F760 3FE00
- **Layer 4 (closable now)** (7): 3B420 3B5A0 3B640 3C040 3D750 3E5F0 3FEA0
- **Needs the virtual-call registry** (22): 38090* 39070 39620 39790* 397E0 3B940 3BCD0 3BDD0 3C060* 3C150 3C2B0 3C310* 3D830 3E210 3E230* 3E3C0 3E660 3F4E0 3F9E0 3FE20 402C0 40300
- **Blocked** (13): 38890* 38DF0* 39260 39410* 39850* 3CE10 3CF20 3D170 3D210 3D5D0 3D610 40330 404C0

#### S2 function list (202 functions; `*` = not in functions.csv, `^` = in the M12 frontier)

- **Layer 1 (closable now)** (86): 11000^ 11B60^ 11BD0^ 11C80^ 11C90^ 11CA0^ 126D0^ 126F0^ 12710^ 12730^ 12750^ 12760^ 127B0^ 127C0^ 127E0^ 127F0^ 12840^ 12870^ 12890^ 128C0^ 128E0^ 12910^ 12930^ 129B0^ 129C0^ 129D0^ 129F0^ 12A00^ 12A20^ 12AC0^ 13FF0 14870* 149D0^ 149E0^ 149F0^ 14A10^ 14A80^ 14C30^ 14C60^ 14C80^ 14ED0 14F90 15010^ 15090^ 150B0^ 150D0^ 150F0^ 15480^ 15520^ 15BA0^ 15D10^ 16040 161B0^ 16200^ 16220^ 16240^ 16260^ 162A0^ 162E0^ 16320^ 16360^ 163D0 169D0^ 16B40^ 17220^ 17670 17860 17940^ 179B0^ 179E0^ 17A50^ 17AF0^ 17BC0^ 17CC0^ 17DF0^ 17EC0^ 180C0^ 18870^ 194B0^ 19680 196F0 19770 197E0^ 19800^ 19C90^ 1B4C0^
- **Layer 2 (closable now)** (37): 11BE0 11C20 11CE0 12020 121D0 12BE0 131A0 14610 14960 14A40 14CA0 14E20 14F20 14FD0 15040 15110* 15420 15D50 15D90 16160 16A30 16F40 178D0 17D90 17F60 17FD0 181F0 18260 18920 19760 19970 1A480 1AFE0 1B3A0 1B400 1B500 1BE50
- **Layer 3 (closable now)** (16): 12100 121B0 131D0 13FC0 147A0 14E80 15130 16DA0 19570 195F0 1A0A0 1AC20 1B5C0 1D570 1D7B0 1D810
- **Layer 4 (closable now)** (6): 12170 121E0 14840 1A860 1D940 1D950
- **Layer 5 (closable now)** (2): 178B0 1D6D0
- **Layer 6 (closable now)** (1): 1D920
- **Needs the virtual-call registry** (46): 11070 110A0 11220 11260 112A0 112D0 11450 11490 114D0 11500 11680 116C0 11700 11730 118B0 118F0 11930 11960 11AE0 11B20 11B90 11D00 11DA0 11E40 11EE0 11F80 12390 12580 125E0 12680 12980 12BF0 12C80 131F0 140D0 141E0 14280 14370 14680 146E0 14700 14720* 149B0 14AA0 14CE0 15F90
- **Blocked** (8): 12210 123E0 12770 12AE0 12C10 13930 13A80 13F80

#### S3 function list (217 functions; `*` = not in functions.csv, `^` = in the M12 frontier)

- **Layer 1 (closable now)** (59): C0050^ C05A0^ C0670^ C0690^ C0880^ C0A20^ C0A60^ C0EF0^ C0FE0^ C12F0^ C1300^ C13E0^ C1440^ C1450^ C1490^ C1530^ C1670^ C1810^ C1820^ C1B30^ C1DF0^ C1F20^ C2420^ C2470^ C2700* C2AA0* C2B70^ C2EF0^ C30C0* C3100* C3350* C33C0* C3CF0^ C3D90* C3DA0* C3DC0* C3E60* C3F30* C3F90^ C4060^ C4090^ C41D0* C41F0* C42A0* C42E0* C44D0^ C4A90^ C5490* C55F0* C5B90* C5E50* C5EA0 C5EE0^ C6090^ C7B90* C7CD0* C7CF0* C7DB0* C7DD0*
- **Layer 2 (closable now)** (35): C02D0 C0490* C04A0* C05C0 C05F0 C0620 C0650 C06A0 C06D0 C0980 C0EB0 C1270 C1630 C1F00* C2010 C22C0* C23D0 C2410 C2730 C2840 C2900 C2DE0 C2FC0* C3BE0 C3D70* C4070* C40A0 C44F0 C59E0 C5AD0 C5DB0* C60C0 C62B0* C6460* C7BB0*
- **Layer 3 (closable now)** (16): C07B0 C08F0 C1D40 C23F0 C31B0* C3410 C3670 C4960 C4E50 C5A10 C5B40 C67A0 C6B90 C6BF0 C7240 C7C70
- **Layer 4 (closable now)** (15): C0A90 C1EA0 C2030 C21B0* C3800* C3860 C4C60* C4CF0 C57E0 C5800 C5830 C6820 C6A90 C71F0 C7210
- **Layer 5 (closable now)** (6): C23B0 C2630* C5810 C6B50 C7220 C7910
- **Needs the virtual-call registry** (85): C0470* C0700 C0AC0 C0B30 C0D90 C0DE0 C0E00 C0F70 C1050 C1160 C1340 C1690 C1730 C1770 C1E60 C20A0 C20D0* C2480 C2500 C2560 C25D0 C29C0 C2F30* C2F40* C2F50* C2F60* C2F70* C2F80* C2F90* C2FA0* C2FB0* C2FE0 C3140 C36F0 C3970 C39E0* C3A20* C3A60 C3B40 C3B60 C41B0 C4510 C4670* C47F0* C4850 C4A10* C4B70 C4BE0 C4EB0* C5040* C5170* C51D0 C5270* C52E0 C5380 C53D0 C54B0 C5500 C5610 C5670 C58A0* C5910 C5940 C5970 C59A0 C5B10 C5B50 C5B70 C6150 C6670 C6690 C6950 C6C40 C6D60 C6E70 C6F90 C70A0 C7330* C74B0 C7720 C7A70* C7B30 C7D40* C7E20* C7E90*
- **Blocked** (1): C04D0

## Appendix B. All 859 frontier functions [I]

Columns:
- **Convention:** the callee-side classification with its `RET n`.
- **Writes:**
  - `this`;
  - `arg` (a stack-argument pointer);
  - `edx`;
  - `deref` (a pointer loaded from `this` or an argument);
  - `*global` (a singleton's object);
  - `global table`;
  - `globals` (.data/.bss);
  - `?` (an untraced base).
- **Call sites:** direct calls and tail jumps from all code, plus data references.
- **Group:** `obj` = called on that global object [V by construction]; `*[g]` = on the singleton stored at g [V]; `vt X?` = vtable by caller vote [I].
- **Scope:** S1/S2/S3.

| Address | Size | Convention (RET n) | Shape | FP | Writes | Call sites | Group | Scope |
|---|---|---|---|---|---|---|---|---|
| 00011000 | 107 | thiscall 0 | constructor/destructor (stores a vtable, leaf) | - | *global,deref,this | 368 | vt 1C4390? | S2 |
| 00011B60 | 42 | thiscall 8 | linked-list walk (p = p->next) | - | deref,this | 1 | vt 1C4390? | S2 |
| 00011BD0 | 4 | thiscall 0 | getter (field or global) | - | - | 120 | vt 1D1B68? | S2 |
| 00011C80 | 3 | stdcall 4 | empty (ret / ret n) | - | - | 12 +762 data |  | S2 |
| 00011C90 | 1 | cdecl | empty (ret / ret n) | - | - | 20 +1750 data |  | S2 |
| 00011CA0 | 52 | thiscall 0 | straight-line, writes | - | this | 5 | vt 1C4C88? | S2 |
| 000126D0 | 28 | thiscall 4 | straight-line, writes | - | this | 24 | *[22FCE0] | S2 |
| 000126F0 | 28 | thiscall 4 | straight-line, writes | - | this | 4 | *[22FCE0] | S2 |
| 00012710 | 28 | thiscall 4 | straight-line, writes | - | this | 8 | *[22FCE0] | S2 |
| 00012730 | 28 | thiscall 4 | straight-line, writes | - | this | 17 | *[22FCE0] | S2 |
| 00012750 | 8 | thiscall 0 | setter (field or global) | - | this | 28 +2 data | *[22FCE0] | S2 |
| 00012760 | 8 | thiscall 0 | setter (field or global) | - | this | 1 | *[22FCE0] | S2 |
| 000127B0 | 13 | thiscall 4 | setter (field or global) | - | this | 4 | *[22FCE0] | S2 |
| 000127C0 | 18 | thiscall 8 | setter (field or global) | - | this | 351 | *[22FCE0] | S2 |
| 000127E0 | 14 | thiscall 4 | getter (field or global) | - | - | 287 | *[22FCE0] | S2 |
| 000127F0 | 74 | stdcall 4 | straight-line, writes | - | ?,arg | 5 |  | S2 |
| 00012840 | 46 | stdcall 4 | straight-line, writes | - | deref | 2 |  | S2 |
| 00012870 | 29 | thiscall 8 | straight-line, writes | - | this | 1 | *[22FCE0] | S2 |
| 00012890 | 33 | thiscall 4 | straight-line, writes | - | this | 2 | *[22FCE0] | S2 |
| 000128C0 | 23 | thiscall 4 | straight-line, reads only | - | - | 1422 | *[22FCE0] | S2 |
| 000128E0 | 38 | thiscall 8 | loop (array / table scan) | - | - | 119 |  | S2 |
| 00012910 | 23 | thiscall 4 | straight-line, reads only | - | - | 4 | *[22FCE0] | S2 |
| 00012930 | 71 | thiscall 8 | straight-line, writes | - | ?,this | 1 | *[22FCE0] | S2 |
| 000129B0 | 8 | thiscall 0 | setter (field or global) | - | this | 1 | *[22FCE0] | S2 |
| 000129C0 | 10 | thiscall 4 | setter (field or global) | - | this | 2 | *[22FCE0] | S2 |
| 000129D0 | 27 | thiscall 0 | setter (field or global) | - | this | 5 | *[22FCE0] | S2 |
| 000129F0 | 7 | thiscall 0 | getter (field or global) | - | - | 5 | *[22FCE0] | S2 |
| 00012A00 | 32 | thiscall 4 | straight-line, writes | - | arg,deref,this | 5 | *[22FCE0] | S2 |
| 00012A20 | 156 | thiscall 4 | loop (array / table scan) | - | ?,deref,this | 8 | *[22FCE0] | S2 |
| 00012AC0 | 17 | thiscall 8 | setter (field or global) | - | this | 4 | *[22FCE0] | S2 |
| 000149D0 | 4 | thiscall 0 | getter (field or global) | - | - | 11 | obj 1EFFB0 | S2 |
| 000149E0 | 4 | thiscall 0 | getter (field or global) | - | - | 5 | obj 1EB938 | S2 |
| 000149F0 | 21 | thiscall 4 | straight-line, writes | - | this | 2 | obj 1EB938 | S2 |
| 00014A10 | 42 | thiscall 4 | straight-line, writes | - | arg | 5 | obj 1EB938 | S2 |
| 00014A80 | 26 | thiscall 4 | straight-line, writes | - | this | 1 | obj 1EB938 | S2 |
| 00014C30 | 37 | thiscall 8 | straight-line, writes | - | arg | 5 | obj 1EB938 | S2 |
| 00014C60 | 28 | thiscall 4 | straight-line, reads only | - | - | 2 | obj 1EB938 | S2 |
| 00014C80 | 28 | thiscall 4 | straight-line, reads only | - | - | 1 | obj 1EB938 | S2 |
| 00015010 | 46 | stdcall 16 | straight-line, writes | - | arg | 7 |  | S2 |
| 00015090 | 26 | stdcall 8 | straight-line, reads only | - | - | 1 |  | S2 |
| 000150B0 | 25 | stdcall 8 | straight-line, writes | - | ? | 1 |  | S2 |
| 000150D0 | 27 | stdcall 8 | straight-line, reads only | - | - | 1 |  | S2 |
| 000150F0 | 26 | stdcall 8 | straight-line, writes | - | ? | 1 |  | S2 |
| 00015480 | 153 | thiscall 0 | calls decompiled functions | - | ?,this | 4 | vt 1CD730? | S2 |
| 00015520 | 1659 | thiscall 0 | float math (x87 y, SSE n) | x87 | ?,deref,this | 6 | vt 1CE3A0? | S2 |
| 00015BA0 | 368 | thiscall 0 | float math (x87 y, SSE n) | x87 | - | 1 | vt 1CE3A0? | S2 |
| 00015D10 | 58 | thiscall 4 | straight-line, writes | - | ?,this | 6 | vt 1CE3A0? | S2 |
| 000161B0 | 76 | thiscall 0 | straight-line, writes | - | this | 1 | obj 22FCE8 | S2 |
| 00016200 | 22 | thiscall 4 | straight-line, writes | - | arg,deref,this | 1 | obj 22FCE8 | S2 |
| 00016220 | 24 | thiscall 4 | straight-line, writes | - | arg,deref,this | 1 | obj 22FCE8 | S2 |
| 00016240 | 24 | thiscall 4 | straight-line, writes | - | arg,deref,this | 27 | obj 22FCE8 | S2 |
| 00016260 | 55 | thiscall 8 | straight-line, writes | - | arg,deref,this | 52 | obj 22FCE8 | S2 |
| 000162A0 | 57 | thiscall 4 | straight-line, writes | - | arg,deref,this | 70 | obj 22FCE8 | S2 |
| 000162E0 | 57 | thiscall 4 | straight-line, writes | - | arg,deref,this | 3 | obj 22FCE8 | S2 |
| 00016320 | 57 | thiscall 4 | straight-line, writes | - | arg,deref,this | 9 | obj 22FCE8 | S2 |
| 00016360 | 97 | stdcall 8 | float math (x87 y, SSE n) | x87 | - | 3 |  | S2 |
| 000169D0 | 82 | stdcall 12 | float math (x87 y, SSE n) | x87 | - | 2 |  | S2 |
| 00016B40 | 603 | stdcall 12 | float math (x87 y, SSE n) | x87 | - | 3 |  | S2 |
| 00017220 | 1095 | stdcall 12 | float math (x87 y, SSE n) | x87 | - | 1 |  | S2 |
| 00017940 | 104 | thiscall 16 | linked-list walk (p = p->next) | - | ? | 1 | obj 22FCE8 | S2 |
| 000179B0 | 42 | thiscall 4 | linked-list walk (p = p->next) | - | - | 7 | obj 22FCE8 | S2 |
| 000179E0 | 101 | thiscall 24 | linked-list walk (p = p->next) | - | ? | 1 | obj 22FCE8 | S2 |
| 00017A50 | 155 | stdcall 12 | float math (x87 y, SSE n) | x87 | arg | 3 |  | S2 |
| 00017AF0 | 205 | stdcall 16 | float math (x87 y, SSE n) | x87 | arg | 2 |  | S2 |
| 00017BC0 | 252 | stdcall 16 | float math (x87 y, SSE n) | x87 | arg | 1 |  | S2 |
| 00017CC0 | 202 | stdcall 12 | float math (x87 y, SSE n) | x87 | arg | 16 |  | S2 |
| 00017DF0 | 202 | stdcall 12 | float math (x87 y, SSE n) | x87 | arg | 6 |  | S2 |
| 00017EC0 | 153 | stdcall 8 | float math (x87 y, SSE n) | x87 | arg | 5 |  | S2 |
| 000180C0 | 294 | stdcall 8 | float math (x87 y, SSE n) | x87 | arg | 2 |  | S2 |
| 00018870 | 171 | stdcall 16 | float math (x87 y, SSE n) | x87 | - | 24 |  | S2 |
| 000194B0 | 182 | stdcall 8 | float math (x87 y, SSE n) | x87 | arg | 32 |  | S2 |
| 000197E0 | 21 | stdcall 8 | straight-line, writes | - | arg | 1 |  | S2 |
| 00019800 | 359 | cdecl | rep stos/movs (memset/memcpy inlined) | x87 | arg | 6 |  | S2 |
| 00019C90 | 1034 | thiscall 8 | float math (x87 y, SSE n) | x87 | ?,arg,deref,this | 1 |  | S2 |
| 0001B4C0 | 50 | thiscall 8 | linked-list walk (p = p->next) | - | ? | 3 | obj 22FCE8 | S2 |
| 0001DF30 | 375 | thiscall 0 | float math (x87 y, SSE n) | x87 | deref | 1 | obj 1EBABC |  |
| 0001EAA0 | 309 | thiscall 8 | float math (x87 y, SSE n) | x87 | - | 1 | vt 1C4BA8? |  |
| 0001EBE0 | 378 | thiscall 16 | linked-list walk (p = p->next) | - | arg | 1 | vt 1C4BA8? |  |
| 0001ED60 | 103 | thiscall 12 | loop (array / table scan) | - | arg | 1 | vt 1C4BA8? |  |
| 0001F750 | 195 | thiscall 4 | float math (x87 y, SSE n) | x87 | - | 1 | vt 1C4BA8? |  |
| 00023A30 | 33 | thiscall 4 | straight-line, writes | - | this | 3 | vt 1C4BA8? |  |
| 00023A60 | 33 | thiscall 4 | straight-line, writes | - | this | 4 | vt 1C4BA8? |  |
| 00023A90 | 13 | thiscall 4 | setter (field or global) | - | this | 2 | vt 1C4BA8? |  |
| 00023AA0 | 13 | thiscall 4 | setter (field or global) | - | this | 3 | vt 1C4BA8? |  |
| 00023AB0 | 13 | thiscall 4 | setter (field or global) | - | this | 2 | vt 1C4BA8? |  |
| 00023AC0 | 13 | thiscall 4 | setter (field or global) | - | this | 3 | vt 1C4BA8? |  |
| 00023AD0 | 178 | thiscall 4 | float math (x87 y, SSE n) | x87 | this | 3 | vt 1C4BA8? |  |
| 00023B90 | 179 | thiscall 8 | float math (x87 y, SSE n) | x87 | this | 2 | vt 1C4BA8? |  |
| 00024390 | 20 | cdecl | calls decompiled functions | - | - | 1 |  |  |
| 000243B0 | 18 | cdecl | wrapper (calls/jumps to a decompiled function) | - | - | 21 |  |  |
| 00024480 | 178 | thiscall 4 | float math (x87 y, SSE n) | x87 | this | 1 | vt 1CB0A8? |  |
| 00024540 | 179 | thiscall 8 | float math (x87 y, SSE n) | x87 | this | 1 | vt 1DA350? |  |
| 00024AE0 | 388 | thiscall 0 | calls decompiled functions | - | deref | 1 | obj 1EC050 |  |
| 00024D60 | 76 | thiscall 8 | straight-line, writes | - | ? | 1 | vt 1C4D58? |  |
| 00024DB0 | 95 | thiscall 0 | loop (array / table scan) | - | - | 1 | vt 1C4D58? |  |
| 000252E0 | 39 | cdecl | loop (array / table scan) | - | arg | 53 |  |  |
| 00026230 | 65 | thiscall 4 | calls decompiled functions | - | this | 0 +1 data |  |  |
| 00026280 | 40 | thiscall 4 | calls decompiled functions | - | this | 0 +1 data |  |  |
| 000264D0 | 75 | thiscall 4 | calls decompiled functions | - | this | 0 +1 data |  |  |
| 00026520 | 40 | thiscall 4 | calls decompiled functions | - | this | 0 +1 data |  |  |
| 00026550 | 75 | thiscall 4 | calls decompiled functions | - | this | 0 +1 data |  |  |
| 000265A0 | 40 | thiscall 4 | calls decompiled functions | - | this | 0 +1 data |  |  |
| 00027CD0 | 100 | custom(eax) 0 | straight-line, writes | - | this | 3 |  |  |
| 0002A9B0 | 84 | custom(eax) 0 | loop (array / table scan) | - | ?,deref | 1 |  |  |
| 0002AA10 | 48 | custom(eax,esi) 0 | loop (array / table scan) | - | ? | 1 |  |  |
| 0002ABC0 | 43 | cdecl | loop (array / table scan) | - | - | 4 |  |  |
| 0002D480 | 231 | cdecl | straight-line, writes | - | globals | 1 |  |  |
| 0002F420 | 381 | thiscall 4 | calls decompiled functions | - | this | 0 +1 data |  |  |
| 00031530 | 35 | thiscall 4 | linked-list walk (p = p->next) | - | - | 2 |  |  |
| 00033800 | 8 | stdcall 4 | return constant | - | - | 2 +2 data |  |  |
| 00033B70 | 40 | thiscall 4 | linked-list walk (p = p->next) | - | - | 1 +1 data |  |  |
| 00036AF0 | 93 | cdecl | linked-list walk (p = p->next) | - | deref | 2 |  |  |
| 00036BB0 | 111 | cdecl | loop (array / table scan) | - | ? | 6 |  |  |
| 00038860 | 43 | cdecl | loop (array / table scan) | - | - | 3 |  | S1 |
| 00039B50 | 117 | thiscall 4 | straight-line, reads only | - | - | 2 |  | S1 |
| 00039BE0 | 124 | thiscall 4 | straight-line, writes | - | ? | 2 |  | S1 |
| 00039C70 | 4 | thiscall 0 | setter (field or global) | - | this | 2 | obj 1EFFB0 | S1 |
| 00039C80 | 10 | thiscall 4 | setter (field or global) | - | this | 3 | obj 1EFFB0 | S1 |
| 00039C90 | 10 | thiscall 4 | setter (field or global) | - | this | 3 | obj 1EFFB0 | S1 |
| 00039CA0 | 4 | thiscall 0 | getter (field or global) | - | - | 2 | obj 1EFFB0 | S1 |
| 00039CF0 | 31 | thiscall 4 | straight-line, writes | - | this | 1 | obj 1EFFB0 | S1 |
| 00039D10 | 36 | thiscall 4 | straight-line, reads only | - | - | 13 | obj 1EFFB0 | S1 |
| 00039E10 | 41 | thiscall 4 | straight-line, writes | - | ? | 1 |  | S1 |
| 00039E40 | 52 | thiscall 4 | straight-line, reads only | - | - | 1 | obj 1EFFB0 | S1 |
| 00039E80 | 47 | thiscall 4 | straight-line, writes | - | this | 4 | obj 1EFFB0 | S1 |
| 00039EB0 | 52 | thiscall 4 | straight-line, reads only | - | - | 1 | obj 1EFFB0 | S1 |
| 00039EF0 | 73 | thiscall 4 | straight-line, reads only | - | - | 2 | obj 1EFFB0 | S1 |
| 00039F40 | 18 | thiscall 0 | rep stos/movs (memset/memcpy inlined) | - | this | 1 | obj 1EFFB0 | S1 |
| 00039F60 | 97 | thiscall 0 | straight-line, writes | - | this | 1 | obj 1EFFB0 | S1 |
| 00039FD0 | 197 | thiscall 0 | loop (array / table scan) | - | - | 4 | obj 1EFFB0 | S1 |
| 0003A0A0 | 139 | stdcall 4 | loop (array / table scan) | - | - | 1 |  | S1 |
| 0003A130 | 371 | thiscall 4 | loop (array / table scan) | - | - | 2 |  | S1 |
| 0003A2B0 | 60 | thiscall 8 | straight-line, reads only | - | - | 4 | obj 1EFFB0 | S1 |
| 0003A2F0 | 78 | thiscall 8 | straight-line, writes | - | ? | 1 |  | S1 |
| 0003A340 | 96 | thiscall 12 | straight-line, reads only | - | - | 4 | obj 1EFFB0 | S1 |
| 0003A3A0 | 93 | thiscall 16 | straight-line, writes | - | this | 4 | obj 1EFFB0 | S1 |
| 0003A400 | 146 | thiscall 16 | straight-line, writes | - | this | 2 | obj 1EFFB0 | S1 |
| 0003A4A0 | 23 | thiscall 8 | setter (field or global) | - | this | 4 | obj 1EFFB0 | S1 |
| 0003A4C0 | 27 | thiscall 8 | straight-line, writes | - | arg | 3 | obj 1EFFB0 | S1 |
| 0003A4E0 | 13 | thiscall 4 | setter (field or global) | - | this | 1 | obj 1EFFB0 | S1 |
| 0003A4F0 | 7 | thiscall 0 | getter (field or global) | - | - | 2 | obj 1EFFB0 | S1 |
| 0003A500 | 13 | thiscall 4 | setter (field or global) | - | this | 1 | obj 1EFFB0 | S1 |
| 0003A510 | 7 | thiscall 0 | getter (field or global) | - | - | 2 | obj 1EFFB0 | S1 |
| 0003A520 | 41 | thiscall 4 | straight-line, writes | - | ? | 1 |  | S1 |
| 0003A550 | 41 | thiscall 4 | straight-line, writes | - | ? | 2 |  | S1 |
| 0003A580 | 52 | thiscall 4 | straight-line, reads only | - | - | 2 | obj 1EFFB0 | S1 |
| 0003A5C0 | 197 | thiscall 0 | loop (array / table scan) | - | - | 1 | obj 1EFFB0 | S1 |
| 0003A690 | 164 | thiscall 16 | rep stos/movs (memset/memcpy inlined) | - | arg | 7 | obj 1EFFB0 | S1 |
| 0003A750 | 42 | thiscall 4 | straight-line, writes | - | this | 1 | obj 1EFFB0 | S1 |
| 0003A780 | 47 | thiscall 4 | straight-line, reads only | - | - | 1 | obj 1EFFB0 | S1 |
| 0003A7B0 | 54 | thiscall 8 | straight-line, writes | - | this | 1 | obj 1EFFB0 | S1 |
| 0003A7F0 | 34 | thiscall 16 | straight-line, writes | - | this | 9 | obj 1EFFB0 | S1 |
| 0003A820 | 30 | thiscall 12 | straight-line, reads only | - | - | 7 | obj 1EFFB0 | S1 |
| 0003A840 | 34 | thiscall 16 | straight-line, writes | - | this | 7 | obj 1EFFB0 | S1 |
| 0003A870 | 30 | thiscall 12 | straight-line, reads only | - | - | 10 | obj 1EFFB0 | S1 |
| 0003A890 | 41 | thiscall 4 | straight-line, writes | - | ? | 2 |  | S1 |
| 0003A8C0 | 52 | thiscall 4 | straight-line, reads only | - | - | 2 | obj 1EFFB0 | S1 |
| 0003A900 | 4 | thiscall 0 | setter (field or global) | - | this | 1 | vt 1CCEB8? | S1 |
| 0003A910 | 6 | cdecl | return constant | - | - | 6 |  | S1 |
| 0003A920 | 575 | thiscall 4 | rep stos/movs (memset/memcpy inlined) | - | ? | 1 |  | S1 |
| 0003AB60 | 661 | thiscall 4 | rep stos/movs (memset/memcpy inlined) | - | ?,arg,this | 1 | obj 1EFFB0 | S1 |
| 0003AE00 | 32 | thiscall 4 | straight-line, writes | - | arg | 1 | obj 1EFFB0 | S1 |
| 0003AE20 | 104 | thiscall 4 | rep stos/movs (memset/memcpy inlined) | - | ?,arg,this | 2 | obj 1EFFB0 | S1 |
| 0003AEA0 | 43 | thiscall 4 | straight-line, writes | - | this | 2 | obj 1EFFB0 | S1 |
| 0003B3C0 | 81 | thiscall 0 | loop (array / table scan) | - | this | 1 | obj 1EFFB0 | S1 |
| 0003B680 | 23 | thiscall 0 | rep stos/movs (memset/memcpy inlined) | - | this | 3 | obj 1EFFB0 | S1 |
| 0003B6A0 | 80 | thiscall 0 | rep stos/movs (memset/memcpy inlined) | - | global table,this | 1 | obj 1EFFB0 | S1 |
| 0003B6F0 | 146 | thiscall 0 | rep stos/movs (memset/memcpy inlined) | - | global table,this | 1 | obj 1EFFB0 | S1 |
| 0003B790 | 39 | thiscall 0 | rep stos/movs (memset/memcpy inlined) | - | global table,this | 1 | obj 1EFFB0 | S1 |
| 0003B7E0 | 326 | thiscall 12 | rep stos/movs (memset/memcpy inlined) | - | ?,this | 5 | obj 1EFFB0 | S1 |
| 0003BD80 | 75 | thiscall 12 | straight-line, writes | - | ?,this | 1 |  | S1 |
| 0003C730 | 85 | stdcall 4 | straight-line, reads only | - | - | 2 |  | S1 |
| 0003C790 | 140 | stdcall 8 | loop (array / table scan) | - | - | 2 |  | S1 |
| 0003C830 | 46 | stdcall 4 | loop (array / table scan) | - | - | 1 |  | S1 |
| 0003C860 | 103 | stdcall 8 | loop (array / table scan) | - | - | 3 |  | S1 |
| 0003C8D0 | 270 | thiscall 4 | straight-line, writes | - | this | 1 | vt 1DA350? | S1 |
| 0003E430 | 10 | thiscall 4 | setter (field or global) | - | this | 5 | vt 1CCA80? | S1 |
| 0003E440 | 10 | thiscall 4 | setter (field or global) | - | this | 1 |  | S1 |
| 0003E450 | 413 | thiscall 0 | float math (x87 y, SSE n) | x87 | - | 1 | vt 1CA4C8? | S1 |
| 0003E690 | 87 | thiscall 0 | constructor/destructor (stores a vtable, leaf) | - | this | 1 | obj 2314B0 | S1 |
| 0003E6F0 | 34 | thiscall 4 | straight-line, writes | - | arg,deref,this | 1 | obj 2314B0 | S1 |
| 0003E720 | 42 | thiscall 4 | linked-list walk (p = p->next) | - | - | 18 | obj 2314B0 | S1 |
| 0003E750 | 7 | thiscall 0 | getter (field or global) | - | - | 2 | obj 2314B0 | S1 |
| 0003E760 | 49 | thiscall 0 | linked-list walk (p = p->next) | - | - | 1 | obj 2314B0 | S1 |
| 0003E7A0 | 129 | thiscall 4 | linked-list walk (p = p->next) | - | - | 2 | obj 2314B0 | S1 |
| 0003E830 | 59 | thiscall 8 | linked-list walk (p = p->next) | - | - | 5 | obj 2314B0 | S1 |
| 0003E870 | 59 | thiscall 4 | linked-list walk (p = p->next) | - | - | 5 | obj 2314B0 | S1 |
| 0003E8B0 | 119 | thiscall 4 | linked-list walk (p = p->next) | - | - | 1 | obj 2314B0 | S1 |
| 0003E9A0 | 19 | thiscall 0 | setter (field or global) | - | this | 1 | obj 2314B0 | S1 |
| 0003EBC0 | 383 | thiscall 0 | float math (x87 y, SSE n) | x87 | ?,this | 1 | vt 1CA558? | S1 |
| 0003EE20 | 77 | cdecl | straight-line, writes | - | arg | 1 |  | S1 |
| 0003F410 | 53 | thiscall 8 | linked-list walk (p = p->next) | - | ? | 49 | obj 2314B0 | S1 |
| 0003F450 | 51 | thiscall 4 | linked-list walk (p = p->next) | - | - | 2 | obj 2314B0 | S1 |
| 0003F490 | 68 | thiscall 8 | linked-list walk (p = p->next) | - | ? | 2 | obj 2314B0 | S1 |
| 00042D80 | 178 | thiscall 8 | rep stos/movs (memset/memcpy inlined) | - | ?,arg | 1 | obj 1F90C0 |  |
| 00042E80 | 29 | thiscall 0 | rep stos/movs (memset/memcpy inlined) | - | this | 1 |  |  |
| 000436D0 | 33 | thiscall 4 | linked-list walk (p = p->next) | - | - | 1 | obj 1F9138 |  |
| 00043700 | 3 | thiscall 0 | getter (field or global) | - | - | 202 | obj 1FC724 |  |
| 00044BA0 | 147 | thiscall 0 | straight-line, writes | - | deref,this | 1 | vt 1CA788? |  |
| 00044C40 | 77 | stdcall 4 | float math (x87 y, SSE n) | x87 | - | 3 |  |  |
| 000450E0 | 318 | thiscall 20 | rep stos/movs (memset/memcpy inlined) | x87 | ? | 2 | vt 1CA788? |  |
| 000466D0 | 42 | thiscall 0 | rep stos/movs (memset/memcpy inlined) | - | ?,this | 37 | obj 1F93C8 |  |
| 00046700 | 54 | thiscall 4 | rep stos/movs (memset/memcpy inlined) | - | ?,this | 9 | obj 1F93C8 |  |
| 00046740 | 48 | thiscall 4 | rep stos/movs (memset/memcpy inlined) | - | ?,this | 53 | obj 1F93C8 |  |
| 00046770 | 417 | thiscall 0 | float math (x87 y, SSE n) | x87 | - | 1 | vt 1D2788? |  |
| 00046920 | 23 | stdcall 4 | rep stos/movs (memset/memcpy inlined) | - | arg | 13 |  |  |
| 00047E10 | 71 | thiscall 8 | straight-line, writes | - | this | 5 | vt 1CC12C? |  |
| 00047E60 | 61 | stdcall 4 | linked-list walk (p = p->next) | - | deref | 6 |  |  |
| 000480C0 | 56 | thiscall 4 | calls decompiled functions | - | - | 137 | vt 1CE3A0? |  |
| 00048100 | 123 | thiscall 0 | constructor/destructor (stores a vtable, leaf) | - | this | 29 | vt 1CAA8C? |  |
| 0004A6F0 | 83 | cdecl | float math (x87 y, SSE n) | x87 | - | 34 |  |  |
| 0004A750 | 66 | cdecl | calls decompiled functions | - | - | 3 |  |  |
| 0004A7A0 | 68 | cdecl | float math (x87 y, SSE n) | x87 | - | 27 |  |  |
| 0004A7F0 | 46 | cdecl | straight-line, reads only | - | - | 75 |  |  |
| 0004A820 | 122 | cdecl | straight-line, reads only | - | - | 30 |  |  |
| 0004A8A0 | 76 | cdecl | float math (x87 y, SSE n) | x87 | - | 3 |  |  |
| 0004A900 | 5 | cdecl | wrapper (calls/jumps to a decompiled function) | - | - | 1414 |  |  |
| 0004D790 | 40 | thiscall 8 | straight-line, reads only | - | - | 4 |  |  |
| 0004DB30 | 3280 | cdecl | loop (array / table scan) | - | ?,arg | 1 |  |  |
| 0004EAA0 | 28 | cdecl | straight-line, reads only | - | - | 16 |  |  |
| 0004FE50 | 170 | thiscall 4 | loop (array / table scan) | - | - | 1 | vt 1CAB98? |  |
| 0004FF00 | 263 | thiscall 4 | loop (array / table scan) | - | ?,this | 1 | vt 1CAB98? |  |
| 00050CA0 | 23 | thiscall 0 | calls decompiled functions | - | this | 0 +1 data | vt 1CACE0? |  |
| 0005D5C0 | 140 | custom(eax,esi,edi) 0 | calls decompiled functions | - | - | 1 |  |  |
| 0005D650 | 160 | custom(eax,esi,edi) 0 | calls decompiled functions | - | - | 1 |  |  |
| 0005D800 | 119 | custom(eax,esi,edi) 0 | calls decompiled functions | - | ? | 1 |  |  |
| 0005D880 | 120 | custom(eax,esi,edi) 0 | calls decompiled functions | - | ? | 1 |  |  |
| 0005DC90 | 701 | cdecl | rep stos/movs (memset/memcpy inlined) | x87 | ?,arg | 13 |  |  |
| 0005DF50 | 220 | cdecl | float math (x87 y, SSE n) | x87 | arg | 7 |  |  |
| 0005E030 | 212 | cdecl | float math (x87 y, SSE n) | x87 | arg | 260 |  |  |
| 0005F180 | 65 | thiscall 0 | constructor/destructor (stores a vtable, leaf) | - | globals,this | 1 | vt 1CAF70? |  |
| 0005FAF0 | 333 | thiscall 8 | rep stos/movs (memset/memcpy inlined) | x87 | ? | 3 | vt 1CB040? |  |
| 0005FC40 | 301 | thiscall 8 | float math (x87 y, SSE n) | x87 | ? | 3 | vt 1CB040? |  |
| 0005FDB0 | 203 | stdcall 16 | float math (x87 y, SSE n) | x87 | arg | 2 |  |  |
| 0005FE80 | 197 | thiscall 0 | float math (x87 y, SSE n) | x87 | ?,this | 1 | vt 1CB040? |  |
| 00060010 | 264 | stdcall 24 | rep stos/movs (memset/memcpy inlined) | x87 | arg | 3 |  |  |
| 00060120 | 217 | stdcall 16 | rep stos/movs (memset/memcpy inlined) | x87 | arg | 3 |  |  |
| 00060300 | 367 | thiscall 24 | float math (x87 y, SSE n) | x87 | - | 3 |  |  |
| 000606C0 | 108 | thiscall 8 | linked-list walk (p = p->next) | - | deref | 67 | vt 1CD290? |  |
| 00060730 | 121 | thiscall 8 | calls decompiled functions | - | ? | 29 | vt 1CD290? |  |
| 000607B0 | 86 | thiscall 4 | linked-list walk (p = p->next) | - | deref | 39 | vt 1CD290? |  |
| 00060930 | 103 | thiscall 8 | linked-list walk (p = p->next) | - | deref | 63 | vt 1CD290? |  |
| 000609A0 | 54 | thiscall 4 | linked-list walk (p = p->next) | - | globals | 6 | vt 1CD2E0? |  |
| 000609E0 | 86 | thiscall 8 | linked-list walk (p = p->next) | - | deref | 20 | vt 1CD290? |  |
| 00060A40 | 128 | stdcall 4 | straight-line, reads only | - | - | 4 |  |  |
| 00060BD0 | 134 | custom(eax) 0 | float math (x87 y, SSE n) | x87 | - | 2 |  |  |
| 00065800 | 268 | thiscall 0 | float math (x87 y, SSE n) | x87 | deref,this | 1 | obj 1FB804 |  |
| 00065C80 | 33 | cdecl | loop (array / table scan) | - | ? | 8 |  |  |
| 00065F10 | 509 | thiscall 12 | rep stos/movs (memset/memcpy inlined) | - | ? | 4 | obj 1FB820 |  |
| 00066920 | 9 | thiscall 0 | setter (field or global) | - | this | 4 | vt 1C454C? |  |
| 00066930 | 21 | thiscall 0 | straight-line, writes | - | this | 1 | vt 1CDCB0? |  |
| 00066950 | 47 | thiscall 0 | float math (x87 y, SSE n) | x87 | this | 83 | *[257CE4] |  |
| 00066980 | 14 | thiscall 4 | setter (field or global) | - | this | 5 | obj 251F28 |  |
| 00066D80 | 614 | thiscall 0 | float math (x87 y, SSE n) | x87 | deref | 1 | obj 1FB8E8 |  |
| 00066FF0 | 29 | thiscall 0 | linked-list walk (p = p->next) | - | - | 13 | obj 1FB8E8 |  |
| 000671D0 | 76 | thiscall 4 | float math (x87 y, SSE n) | x87 | this | 1 | vt 1C4458? |  |
| 00067380 | 20 | thiscall 4 | straight-line, reads only | - | - | 9 | vt 1D8CD0? |  |
| 000673A0 | 34 | thiscall 8 | straight-line, reads only | - | - | 3 | vt 1D8E88? |  |
| 000676A0 | 132 | thiscall 0 | rep stos/movs (memset/memcpy inlined) | - | deref | 1 | vt 1CB0F8? |  |
| 00067730 | 278 | thiscall 4 | rep stos/movs (memset/memcpy inlined) | - | ?,deref | 2 | vt 1CB0F8? |  |
| 00067850 | 14 | stdcall 4 | getter (field or global) | - | - | 1 |  |  |
| 00067860 | 77 | thiscall 4 | linked-list walk (p = p->next) | - | ?,this | 4 | vt 1CB0F8? |  |
| 00067960 | 17 | thiscall 0 | straight-line, reads only | - | - | 1 | vt 1D8CD0? |  |
| 00067A20 | 27 | thiscall 4 | straight-line, reads only | - | - | 2 |  |  |
| 000685E0 | 235 | thiscall 0 | linked-list walk (p = p->next) | - | ?,deref | 8 | vt 1CB0F8? |  |
| 000686D0 | 247 | thiscall 0 | linked-list walk (p = p->next) | - | ?,deref | 6 | vt 1CB0F8? |  |
| 000687D0 | 220 | thiscall 0 | linked-list walk (p = p->next) | - | ?,deref | 6 | vt 1CB0F8? |  |
| 000688B0 | 234 | thiscall 0 | linked-list walk (p = p->next) | - | ?,deref | 6 | vt 1CB0F8? |  |
| 000694A0 | 26 | thiscall 4 | float math (x87 y, SSE n) | x87 | - | 91 | obj 251F5C |  |
| 0006A1B0 | 60 | thiscall 4 | linked-list walk (p = p->next) | - | - | 2 |  |  |
| 0006A710 | 13 | thiscall 4 | setter (field or global) | - | this | 1 | vt 1D2788? |  |
| 0006A720 | 4 | thiscall 0 | getter (field or global) | - | - | 1 | vt 1CCC98? |  |
| 0006A8D0 | 144 | thiscall 4 | loop (array / table scan) | - | ?,deref,this | 4 | vt 1CCC98? |  |
| 0006A960 | 10 | thiscall 4 | setter (field or global) | - | this | 2 | obj 20C6C0 |  |
| 0006AC10 | 46 | thiscall 4 | straight-line, reads only | - | - | 24 | obj 20C6C0 |  |
| 0006AD20 | 270 | stdcall 4 | float math (x87 y, SSE n) | x87 | - | 2 |  |  |
| 0006AE30 | 206 | stdcall 4 | float math (x87 y, SSE n) | x87 | - | 2 |  |  |
| 0006C610 | 39 | thiscall 4 | linked-list walk (p = p->next) | - | - | 2 | obj 20C750 |  |
| 0006C640 | 64 | thiscall 20 | straight-line, writes | - | arg,deref,this | 2 | obj 20C750 |  |
| 0006C680 | 69 | thiscall 8 | linked-list walk (p = p->next) | - | - | 1 | obj 20C750 |  |
| 0006C6D0 | 13 | thiscall 0 | setter (field or global) | - | this | 1 | obj 20C750 |  |
| 0006DA80 | 95 | thiscall 0 | constructor/destructor (stores a vtable, leaf) | - | this | 1 | obj 251F78 |  |
| 0006DB80 | 36 | thiscall 4 | linked-list walk (p = p->next) | - | - | 15 | obj 251F78 |  |
| 0006DBB0 | 46 | thiscall 0 | linked-list walk (p = p->next) | - | deref,this | 1 | obj 251F78 |  |
| 0006DBE0 | 709 | thiscall 0 | float math (x87 y, SSE n) | x87 | ?,deref | 1 | obj 251F78 |  |
| 0006DEB0 | 44 | thiscall 8 | linked-list walk (p = p->next) | - | ? | 21 | obj 251F78 |  |
| 0006DFC0 | 57 | thiscall 8 | linked-list walk (p = p->next) | - | ? | 18 | obj 251F78 |  |
| 0006E0B0 | 23 | thiscall 8 | straight-line, writes | - | this | 1 | obj 252790 |  |
| 0006E0D0 | 23 | thiscall 8 | straight-line, writes | - | this | 1 | obj 252790 |  |
| 0006E0F0 | 18 | thiscall 4 | setter (field or global) | - | this | 2 | obj 252790 |  |
| 0006E110 | 18 | thiscall 4 | setter (field or global) | - | this | 2 | obj 252790 |  |
| 0006E130 | 87 | thiscall 4 | linked-list walk (p = p->next) | - | - | 265 | obj 252790 |  |
| 0006E970 | 200 | stdcall 8 | loop (array / table scan) | - | ?,arg | 32 |  |  |
| 0006EA40 | 71 | stdcall 4 | loop (array / table scan) | - | ?,arg | 16 |  |  |
| 0006F8C0 | 246 | thiscall 0 | float math (x87 y, SSE n) | x87 | deref | 1 | obj 20CC58 |  |
| 0006FAC0 | 653 | cdecl | loop (array / table scan) | - | globals | 1 |  |  |
| 0006FE00 | 59 | thiscall 4 | loop (array / table scan) | - | arg | 1 | vt 1D7B60? |  |
| 00070460 | 127 | thiscall 8 | float math (x87 y, SSE n) | x87 | arg | 1 |  |  |
| 000704E0 | 72 | thiscall 8 | float math (x87 y, SSE n) | x87 | arg | 1 | vt 1D7BA0? |  |
| 00070530 | 32 | thiscall 12 | straight-line, writes | - | this | 5 | vt 1D7B60? |  |
| 00070730 | 82 | stdcall 4 | straight-line, reads only | - | - | 2 |  |  |
| 000707C0 | 82 | stdcall 4 | straight-line, reads only | - | - | 2 |  |  |
| 00070850 | 17 | thiscall 4 | straight-line, reads only | - | - | 1 | vt 1D7B60? |  |
| 00070870 | 17 | thiscall 4 | straight-line, reads only | - | - | 1 | vt 1D7B60? |  |
| 00070890 | 41 | thiscall 4 | straight-line, reads only | - | - | 1 | vt 1D7B60? |  |
| 000708C0 | 148 | thiscall 0 | straight-line, reads only | - | - | 1 | vt 1CCA80? |  |
| 00070990 | 14 | thiscall 4 | getter (field or global) | - | - | 2 | vt 1D7B60? |  |
| 00072990 | 28 | thiscall 0 | straight-line, reads only | - | - | 6 | vt 1CCB68? |  |
| 00074E50 | 20 | thiscall 4 | straight-line, reads only | - | - | 27 | vt 1D7C20? |  |
| 00074E70 | 34 | thiscall 8 | straight-line, reads only | - | - | 7 | vt 1D7C20? |  |
| 00074EA0 | 35 | thiscall 8 | straight-line, reads only | - | - | 6 | vt 1D8898? |  |
| 00074ED0 | 34 | thiscall 8 | straight-line, reads only | - | - | 2 | vt 1D8638? |  |
| 00074F00 | 13 | thiscall 4 | setter (field or global) | - | this | 2 | vt 1D7C20? |  |
| 00075640 | 150 | thiscall 0 | loop (array / table scan) | - | ?,deref | 1 | vt 1CCCD8? |  |
| 00077B70 | 20 | thiscall 4 | straight-line, reads only | - | - | 13 | vt 1D2A00? |  |
| 00077B90 | 95 | thiscall 8 | linked-list walk (p = p->next) | - | - | 13 | vt 1D2A00? |  |
| 00077BF0 | 24 | thiscall 8 | straight-line, reads only | - | - | 3 | vt 1D2BB0? |  |
| 00077C10 | 25 | thiscall 8 | straight-line, reads only | - | - | 2 | vt 1D2BB0? |  |
| 000791C0 | 75 | thiscall 12 | loop (array / table scan) | - | - | 4 | vt 1CCD18? |  |
| 0007D970 | 148 | thiscall 0 | straight-line, writes | - | this | 4 |  |  |
| 0007EBC0 | 30 | stdcall 4 | float math (x87 y, SSE n) | x87 | - | 4 |  |  |
| 0007EBE0 | 57 | stdcall 4 | float math (x87 y, SSE n) | x87 | - | 4 |  |  |
| 0007EC20 | 207 | stdcall 8 | float math (x87 y, SSE n) | x87 | - | 7 |  |  |
| 0007ECF0 | 50 | stdcall 4 | float math (x87 y, SSE n) | x87 | - | 4 |  |  |
| 0007ED30 | 144 | stdcall 4 | float math (x87 y, SSE n) | x87 | - | 4 |  |  |
| 0007EDC0 | 336 | stdcall 16 | float math (x87 y, SSE n) | x87 | arg | 64 |  |  |
| 0007EF10 | 68 | stdcall 16 | straight-line, writes | - | arg | 4 |  |  |
| 0007EF60 | 22 | stdcall 4 | calls decompiled functions | - | - | 1 |  |  |
| 0007EF80 | 52 | stdcall 4 | float math (x87 y, SSE n) | x87 | - | 2 |  |  |
| 0007EFC0 | 108 | thiscall 4 | float math (x87 y, SSE n) | x87 | - | 2 |  |  |
| 0007F030 | 99 | stdcall 12 | float math (x87 y, SSE n) | x87 | - | 4 |  |  |
| 0007F0A0 | 104 | stdcall 12 | float math (x87 y, SSE n) | x87 | - | 10 |  |  |
| 0007F110 | 37 | stdcall 8 | float math (x87 y, SSE n) | x87 | - | 1 |  |  |
| 0007F340 | 403 | stdcall 12 | float math (x87 y, SSE n) | x87 | arg | 4 |  |  |
| 0007F4E0 | 25 | thiscall 0 | straight-line, reads only | - | - | 2 |  |  |
| 0007F500 | 25 | thiscall 0 | straight-line, reads only | - | - | 3 | vt 1CD518? |  |
| 0007F5B0 | 309 | thiscall 8 | float math (x87 y, SSE n) | x87 | - | 1 |  |  |
| 0007F6F0 | 296 | thiscall 12 | float math (x87 y, SSE n) | x87 | - | 4 |  |  |
| 0007F8B0 | 249 | thiscall 8 | float math (x87 y, SSE n) | x87 | this | 5 |  |  |
| 0007F9B0 | 37 | thiscall 4 | straight-line, writes | - | this | 21 | vt 1CCFF8? |  |
| 0007FA70 | 41 | thiscall 0 | loop (array / table scan) | - | this | 1 |  |  |
| 0007FAF0 | 30 | thiscall 0 | float math (x87 y, SSE n) | x87 | this | 2 |  |  |
| 0007FC60 | 33 | thiscall 4 | straight-line, writes | - | this | 5 |  |  |
| 0007FCC0 | 40 | thiscall 0 | straight-line, reads only | - | - | 9 | vt 1CCFF8? |  |
| 0007FCF0 | 36 | thiscall 4 | straight-line, writes | - | this | 1 | vt 1CD570? |  |
| 0007FDA0 | 201 | thiscall 0 | straight-line, writes | - | this | 3 | vt 1CCFF8? |  |
| 0007FF30 | 82 | thiscall 0 | straight-line, writes | - | this | 1 |  |  |
| 0007FF90 | 21 | thiscall 0 | setter (field or global) | - | this | 1 | vt 1CD570? |  |
| 0007FFB0 | 84 | thiscall 12 | float math (x87 y, SSE n) | x87 | this | 1 | vt 1C4BA8? |  |
| 00080010 | 7 | thiscall 0 | getter (field or global) | - | - | 1 |  |  |
| 00080230 | 228 | cdecl | float math (x87 y, SSE n) | x87 | arg | 3 |  |  |
| 000827B0 | 309 | stdcall 16 | float math (x87 y, SSE n) | x87 | - | 2 |  |  |
| 000851A0 | 58 | thiscall 4 | straight-line, writes | - | this | 3 | vt 1CCE30? |  |
| 00085A60 | 627 | thiscall 4 | float math (x87 y, SSE n) | x87 | ? | 1 |  |  |
| 00086AC0 | 613 | thiscall 4 | float math (x87 y, SSE n) | x87 | ? | 1 | vt 1CD1C0? |  |
| 000881C0 | 572 | stdcall 16 | float math (x87 y, SSE n) | x87 | - | 2 |  |  |
| 00088550 | 203 | stdcall 8 | rep stos/movs (memset/memcpy inlined) | x87 | arg | 1 |  |  |
| 00089AD0 | 128 | thiscall 0 | linked-list walk (p = p->next) | - | - | 1 |  |  |
| 00089B50 | 49 | thiscall 0 | linked-list walk (p = p->next) | - | - | 1 |  |  |
| 00089B90 | 114 | thiscall 0 | linked-list walk (p = p->next) | - | - | 1 |  |  |
| 00091980 | 137 | thiscall 12 | float math (x87 y, SSE n) | x87 | - | 4 |  |  |
| 00091A10 | 67 | thiscall 8 | float math (x87 y, SSE n) | x87 | this | 5 |  |  |
| 00091A60 | 79 | thiscall 0 | float math (x87 y, SSE n) | x87 | this | 8 |  |  |
| 00093CE0 | 3 | cdecl | return constant | - | - | 1 +144 data |  |  |
| 00098090 | 101 | thiscall 0 | float math (x87 y, SSE n) | x87 | - | 2 | vt 1CCFF8? |  |
| 00099D80 | 156 | thiscall 12 | float math (x87 y, SSE n) | x87 | this | 2 |  |  |
| 00099E20 | 72 | thiscall 12 | float math (x87 y, SSE n) | x87 | this | 5 |  |  |
| 00099FC0 | 100 | thiscall 0 | float math (x87 y, SSE n) | x87 | this | 1 |  |  |
| 0009B4B0 | 21 | thiscall 0 | setter (field or global) | - | this | 1 | vt 1CD570? |  |
| 0009BB10 | 21 | thiscall 0 | setter (field or global) | - | this | 3 |  |  |
| 0009BB30 | 11 | thiscall 0 | setter (field or global) | - | this | 1 |  |  |
| 0009CFF0 | 59 | thiscall 0 | straight-line, writes | - | this | 2 | vt 1CCFF8? |  |
| 0009E8E0 | 37 | thiscall 8 | straight-line, writes | - | this | 13 |  |  |
| 000A0120 | 39 | thiscall 4 | straight-line, reads only | - | - | 58 | vt 1CCFF8? |  |
| 000A0150 | 75 | thiscall 8 | straight-line, reads only | - | - | 72 | vt 1CCFF8? |  |
| 000A01A0 | 70 | thiscall 4 | straight-line, reads only | - | - | 1 | vt 1CCFF8? |  |
| 000A01F0 | 72 | thiscall 8 | straight-line, reads only | - | - | 24 | vt 1CCFF8? |  |
| 000A0240 | 17 | stdcall 4 | straight-line, reads only | - | - | 8 |  |  |
| 000A0260 | 17 | stdcall 4 | straight-line, reads only | - | - | 11 |  |  |
| 000A0280 | 83 | thiscall 4 | float math (x87 y, SSE n) | x87 | - | 15 |  |  |
| 000A02E0 | 52 | thiscall 0 | straight-line, reads only | - | - | 2 |  |  |
| 000A0320 | 76 | thiscall 0 | straight-line, reads only | - | - | 7 |  |  |
| 000A0370 | 137 | thiscall 0 | straight-line, writes | - | this | 1 |  |  |
| 000A0400 | 138 | thiscall 0 | straight-line, writes | - | deref,this | 1 |  |  |
| 000A0490 | 89 | thiscall 0 | straight-line, writes | - | this | 1 |  |  |
| 000A04F0 | 36 | thiscall 0 | straight-line, writes | - | this | 2 |  |  |
| 000A0520 | 36 | thiscall 0 | straight-line, writes | - | this | 2 |  |  |
| 000A0550 | 36 | thiscall 0 | straight-line, writes | - | this | 2 |  |  |
| 000A0580 | 129 | thiscall 0 | float math (x87 y, SSE n) | x87 | this | 1 |  |  |
| 000A0DA0 | 115 | thiscall 0 | float math (x87 y, SSE n) | x87 | this | 9 | vt 1CD570? |  |
| 000A2680 | 68 | thiscall 0 | float math (x87 y, SSE n) | x87 | this | 2 |  |  |
| 000A4BD0 | 33 | thiscall 0 | straight-line, writes | - | this | 1 |  |  |
| 000A4C00 | 7 | thiscall 0 | getter (field or global) | - | - | 6 | vt 1D26A8? |  |
| 000A4C30 | 179 | thiscall 8 | float math (x87 y, SSE n) | x87 | this | 1 | vt 1CCFF8? |  |
| 000A5A70 | 73 | thiscall 0 | straight-line, writes | - | this | 0 +1 data |  |  |
| 000A6340 | 23 | thiscall 8 | setter (field or global) | - | this | 2 | vt 1CCFF8? |  |
| 000A6360 | 36 | thiscall 4 | straight-line, writes | - | this | 2 | vt 1CD5C8? |  |
| 000A63F0 | 8 | thiscall 0 | setter (field or global) | - | this | 1 | vt 1CAAB0? |  |
| 000A95B0 | 432 | thiscall 4 | calls decompiled functions | - | ? | 1 | vt 1CD608? |  |
| 000A9760 | 91 | thiscall 16 | straight-line, writes | - | ? | 2 | vt 1CD7B0? |  |
| 000A97C0 | 75 | thiscall 12 | float math (x87 y, SSE n) | x87 | - | 1 | vt 1CD7B0? |  |
| 000ACCE0 | 91 | thiscall 16 | straight-line, writes | - | ? | 2 | vt 1CD7B0? |  |
| 000ACD40 | 75 | thiscall 12 | float math (x87 y, SSE n) | x87 | - | 1 | vt 1CD7B0? |  |
| 000AD2D0 | 102 | thiscall 0 | loop (array / table scan) | - | this | 2 | vt 1CD6E8? |  |
| 000B7840 | 13 | thiscall 4 | setter (field or global) | - | this | 1 | vt 1CD998? |  |
| 000B99D0 | 16 | cdecl | straight-line, reads only | - | - | 18 |  |  |
| 000B99E0 | 367 | cdecl | rep stos/movs (memset/memcpy inlined) | x87 | ?,arg | 3 |  |  |
| 000B9C70 | 66 | cdecl | float math (x87 y, SSE n) | x87 | - | 19 |  |  |
| 000B9D20 | 335 | cdecl | float math (x87 y, SSE n) | x87 | arg | 4 |  |  |
| 000BA510 | 69 | custom(eax) 0 | straight-line, reads only | - | - | 1 |  |  |
| 000BA620 | 67 | custom(eax) 0 | straight-line, reads only | - | - | 1 |  |  |
| 000BA700 | 72 | custom(eax) 0 | straight-line, reads only | - | - | 1 |  |  |
| 000BA890 | 222 | cdecl | loop (array / table scan) | - | - | 3 |  |  |
| 000BAD50 | 45 | thiscall 4 | loop (array / table scan) | - | this | 1 | vt 1CD8C8? |  |
| 000BCC00 | 606 | thiscall 4 | float math (x87 y, SSE n) | x87 | - | 1 | vt 1CDAA0? |  |
| 000BCE60 | 101 | thiscall 16 | straight-line, writes | - | ? | 2 | vt 1CD7B0? |  |
| 000BCED0 | 75 | thiscall 12 | float math (x87 y, SSE n) | x87 | - | 1 | vt 1CD7B0? |  |
| 000BFF60 | 30 | thiscall 0 | straight-line, writes | - | this | 1 | vt 1CCE30? |  |
| 000BFF80 | 202 | thiscall 4 | float math (x87 y, SSE n) | x87 | - | 13 | *[257CE0] |  |
| 000C0050 | 635 | thiscall 0 | float math (x87 y, SSE n) | x87 | ?,this | 1 | vt 1CE320? | S3 |
| 000C05A0 | 18 | stdcall 4 | straight-line, writes | - | *global | 2 |  | S3 |
| 000C0670 | 21 | thiscall 8 | straight-line, writes | - | arg | 2 | vt 1D1E58? | S3 |
| 000C0690 | 15 | thiscall 4 | setter (field or global) | - | this | 3 | vt 1CDFF0? | S3 |
| 000C0880 | 98 | stdcall 8 | straight-line, writes | - | arg | 1 |  | S3 |
| 000C0A20 | 52 | stdcall 8 | straight-line, writes | - | arg | 1 |  | S3 |
| 000C0A60 | 35 | stdcall 8 | straight-line, writes | - | arg | 1 |  | S3 |
| 000C0EF0 | 122 | thiscall 0 | float math (x87 y, SSE n) | x87 | ?,this | 1 | *[257CE4] | S3 |
| 000C0FE0 | 110 | thiscall 4 | loop (array / table scan) | - | ?,this | 2 | vt 1CEDA0? | S3 |
| 000C12F0 | 9 | thiscall 0 | constructor/destructor (stores a vtable, leaf) | - | this | 1 | vt 1CDC58? | S3 |
| 000C1300 | 58 | stdcall 8 | calls decompiled functions | - | - | 31 |  | S3 |
| 000C13E0 | 90 | stdcall 8 | float math (x87 y, SSE n) | x87 | - | 1 |  | S3 |
| 000C1440 | 14 | stdcall 8 | straight-line, reads only | - | - | 12 |  | S3 |
| 000C1450 | 52 | stdcall 12 | straight-line, reads only | - | - | 39 |  | S3 |
| 000C1490 | 151 | stdcall 16 | float math (x87 y, SSE n) | x87 | - | 10 |  | S3 |
| 000C1530 | 241 | stdcall 12 | float math (x87 y, SSE n) | x87 | ?,arg | 5 |  | S3 |
| 000C1670 | 26 | stdcall 4 | straight-line, reads only | - | - | 4 |  | S3 |
| 000C1810 | 14 | stdcall 4 | getter (field or global) | - | - | 20 |  | S3 |
| 000C1820 | 782 | stdcall 12 | float math (x87 y, SSE n) | x87 | arg | 2 |  | S3 |
| 000C1B30 | 514 | stdcall 16 | float math (x87 y, SSE n) | x87 | arg | 2 |  | S3 |
| 000C1DF0 | 102 | stdcall 8 | float math (x87 y, SSE n) | x87 | - | 6 |  | S3 |
| 000C1F20 | 229 | stdcall 12 | float math (x87 y, SSE n) | x87 | arg | 35 |  | S3 |
| 000C2420 | 77 | thiscall 4 | rep stos/movs (memset/memcpy inlined) | - | this | 2 | vt 1CDCF8? | S3 |
| 000C2470 | 7 | thiscall 0 | constructor/destructor (stores a vtable, leaf) | - | this | 3 | vt 1CDCF8? | S3 |
| 000C2B70 | 615 | thiscall 4 | float math (x87 y, SSE n) | x87 | this | 1 | vt 1CDCB0? | S3 |
| 000C2EF0 | 50 | stdcall 8 | float math (x87 y, SSE n) | x87 | arg | 1 |  | S3 |
| 000C3CF0 | 122 | thiscall 0 | float math (x87 y, SSE n) | x87 | ?,this | 1 | *[257CEC] | S3 |
| 000C3F90 | 206 | thiscall 4 | float math (x87 y, SSE n) | x87 | - | 1 |  | S3 |
| 000C4060 | 7 | thiscall 0 | constructor/destructor (stores a vtable, leaf) | - | this | 2 | vt 1CDDA4? | S3 |
| 000C4090 | 16 | thiscall 0 | constructor/destructor (stores a vtable, leaf) | - | this | 5 | vt 1CDDB8? | S3 |
| 000C44D0 | 20 | thiscall 0 | constructor/destructor (stores a vtable, leaf) | - | this | 1 | vt 1CDDCC? | S3 |
| 000C4A90 | 215 | thiscall 8 | float math (x87 y, SSE n) | x87 | this | 2 | vt 1CDE20? | S3 |
| 000C5EE0 | 421 | stdcall 12 | float math (x87 y, SSE n) | x87 | arg | 2 |  | S3 |
| 000C6090 | 47 | thiscall 12 | straight-line, writes | - | arg,this | 0 +13 data |  | S3 |
| 000C83A0 | 89 | thiscall 0 | float math (x87 y, SSE n) | x87 | this | 4 | vt 1CE478? |  |
| 000C8400 | 89 | thiscall 0 | float math (x87 y, SSE n) | x87 | this | 4 | vt 1CE478? |  |
| 000C8460 | 69 | thiscall 0 | float math (x87 y, SSE n) | x87 | this | 4 | vt 1CE478? |  |
| 000C84B0 | 69 | thiscall 0 | float math (x87 y, SSE n) | x87 | this | 4 | vt 1CE478? |  |
| 000C8600 | 128 | thiscall 0 | float math (x87 y, SSE n) | x87 | - | 2 | vt 1CE1C8? |  |
| 000C9E40 | 106 | thiscall 4 | float math (x87 y, SSE n) | x87 | this | 1 | vt 1CE1C8? |  |
| 000CA070 | 44 | thiscall 0 | linked-list walk (p = p->next) | - | this | 1 | vt 1CE1C8? |  |
| 000CC1A0 | 204 | thiscall 0 | float math (x87 y, SSE n) | x87 | ? | 2 | vt 1CE320? |  |
| 000CC4B0 | 130 | thiscall 4 | float math (x87 y, SSE n) | x87 | deref | 12 | vt 1CE7B8? |  |
| 000CC540 | 60 | thiscall 0 | float math (x87 y, SSE n) | x87 | deref | 2 | vt 1CE320? |  |
| 000CC5E0 | 5 | thiscall 0 | straight-line, reads only | - | - | 0 +2 data |  |  |
| 000CC5F0 | 5 | thiscall 0 | straight-line, reads only | - | - | 0 +2 data |  |  |
| 000CC620 | 91 | thiscall 0 | rep stos/movs (memset/memcpy inlined) | - | this | 6 | vt 1CE320? |  |
| 000CD310 | 117 | thiscall 4 | float math (x87 y, SSE n) | x87 | deref | 5 | vt 1CE364? |  |
| 000CD5C0 | 345 | thiscall 0 | float math (x87 y, SSE n) | x87 | ?,this | 4 | vt 1CE364? |  |
| 000CD720 | 162 | stdcall 12 | float math (x87 y, SSE n) | x87 | arg | 4 |  |  |
| 000CD7D0 | 43 | thiscall 0 | constructor/destructor (stores a vtable, leaf) | - | this | 5 | vt 1CE364? |  |
| 000CE8B0 | 281 | thiscall 0 | float math (x87 y, SSE n) | x87 | ?,deref | 4 |  |  |
| 000CFB00 | 54 | thiscall 8 | straight-line, writes | - | this | 2 |  |  |
| 000CFB40 | 12 | thiscall 0 | straight-line, reads only | - | - | 1 |  |  |
| 000CFB50 | 24 | thiscall 0 | straight-line, writes | - | this | 1 |  |  |
| 000D2220 | 187 | thiscall 0 | float math (x87 y, SSE n) | x87 | - | 1 |  |  |
| 000D7540 | 465 | thiscall 4 | float math (x87 y, SSE n) | x87 | ? | 3 | vt 1CE5F0? |  |
| 000D8440 | 281 | thiscall 0 | float math (x87 y, SSE n) | x87 | deref,this | 3 |  |  |
| 000DA5B0 | 181 | thiscall 0 | loop (array / table scan) | - | ?,this | 1 | vt 1CE658? |  |
| 000DADD0 | 15 | thiscall 0 | setter (field or global) | - | this | 2 | vt 1CE63C? |  |
| 000DADE0 | 71 | thiscall 8 | straight-line, writes | - | ? | 2 |  |  |
| 000DC360 | 99 | thiscall 0 | float math (x87 y, SSE n) | x87 | - | 3 |  |  |
| 000DDB30 | 92 | thiscall 0 | float math (x87 y, SSE n) | x87 | deref,this | 2 | vt 1CE7B8? |  |
| 000DDB90 | 92 | thiscall 0 | float math (x87 y, SSE n) | x87 | deref,this | 2 | vt 1CE7B8? |  |
| 000DDBF0 | 92 | thiscall 0 | float math (x87 y, SSE n) | x87 | deref,this | 2 | vt 1CE7B8? |  |
| 000DDC50 | 92 | thiscall 0 | float math (x87 y, SSE n) | x87 | deref,this | 2 | vt 1CE7B8? |  |
| 000DDEF0 | 89 | thiscall 0 | float math (x87 y, SSE n) | x87 | - | 2 |  |  |
| 000E4540 | 139 | stdcall 8 | float math (x87 y, SSE n) | x87 | arg | 1 |  |  |
| 000E6CC0 | 144 | thiscall 0 | float math (x87 y, SSE n) | x87 | this | 0 +1 data |  |  |
| 000E7EB0 | 7 | thiscall 0 | constructor/destructor (stores a vtable, leaf) | - | this | 21 | vt 1CE304? |  |
| 000EB830 | 58 | thiscall 4 | rep stos/movs (memset/memcpy inlined) | - | this | 2 | vt 1CEF20? |  |
| 000EBC60 | 133 | thiscall 4 | float math (x87 y, SSE n) | x87 | arg | 4 | vt 1CEE78? |  |
| 000F2710 | 92 | thiscall 4 | constructor/destructor (stores a vtable, leaf) | - | this | 1 | vt 1CF040? |  |
| 000F3D60 | 58 | thiscall 4 | straight-line, writes | - | ?,this | 1 |  |  |
| 000F4390 | 52 | stdcall 4 | float math (x87 y, SSE n) | x87 | - | 1 |  |  |
| 000F5890 | 69 | thiscall 0 | float math (x87 y, SSE n) | x87 | this | 2 | vt 1CEAC0? |  |
| 000F58E0 | 69 | thiscall 0 | float math (x87 y, SSE n) | x87 | this | 2 | vt 1CEAC0? |  |
| 000F5930 | 128 | thiscall 0 | float math (x87 y, SSE n) | x87 | - | 2 | vt 1CEAC0? |  |
| 000F77F0 | 207 | thiscall 0 | straight-line, writes | - | this | 1 | vt 1CF338? |  |
| 000F7BE0 | 84 | cdecl | straight-line, reads only | - | - | 14 |  |  |
| 000F81B0 | 260 | stdcall 4 | straight-line, reads only | - | - | 4 |  |  |
| 000FA7D0 | 7 | thiscall 0 | getter (field or global) | - | - | 1 | vt 1CCFF8? |  |
| 000FA7E0 | 180 | stdcall 4 | loop (array / table scan) | - | ? | 2 |  |  |
| 000FB280 | 25 | cdecl | straight-line, reads only | - | - | 6 |  |  |
| 000FB2A0 | 25 | cdecl | straight-line, reads only | - | - | 6 |  |  |
| 000FB2C0 | 25 | cdecl | straight-line, reads only | - | - | 3 |  |  |
| 000FB2E0 | 23 | cdecl | straight-line, reads only | - | - | 5 |  |  |
| 000FB5B0 | 7 | thiscall 0 | getter (field or global) | - | - | 1 | vt 1CCFF8? |  |
| 000FB5C0 | 180 | stdcall 4 | loop (array / table scan) | - | ? | 2 |  |  |
| 000FC4A0 | 44 | thiscall 4 | straight-line, writes | - | this | 5 | vt 1CCC58? |  |
| 000FC4D0 | 40 | thiscall 8 | straight-line, writes | - | this | 9 | vt 1D1DD0? |  |
| 000FDDE0 | 11 | thiscall 0 | setter (field or global) | - | this | 1 | vt 1CAAB0? |  |
| 000FE690 | 33 | cdecl | loop (array / table scan) | - | - | 3 |  |  |
| 000FF060 | 42 | thiscall 4 | straight-line, writes | - | this | 2 | vt 1CCDE8? |  |
| 000FF090 | 97 | thiscall 8 | straight-line, writes | - | ?,this | 1 | vt 1CE3A0? |  |
| 00106580 | 8 | thiscall 0 | setter (field or global) | - | this | 1 | vt 1CD4A8? |  |
| 00106590 | 48 | thiscall 4 | straight-line, writes | - | this | 1 | vt 1CD4A8? |  |
| 001077C0 | 15 | thiscall 4 | setter (field or global) | - | this | 5 | vt 1CCB68? |  |
| 00107F40 | 126 | thiscall 20 | rep stos/movs (memset/memcpy inlined) | x87 | ?,this | 2 |  |  |
| 001087D0 | 80 | cdecl | rep stos/movs (memset/memcpy inlined) | - | ?,arg | 41 |  |  |
| 00109FA0 | 149 | thiscall 4 | straight-line, writes | - | this | 1 | vt 1CCFF8? |  |
| 0010A040 | 15 | thiscall 0 | straight-line, reads only | - | - | 1 | vt 1CCFF8? |  |
| 0010E0A0 | 21 | thiscall 4 | setter (field or global) | - | this | 1 |  |  |
| 0010F4B0 | 39 | cdecl | straight-line, writes | - | arg | 2 |  |  |
| 0010FCE0 | 29 | thiscall 0 | straight-line, writes | - | this | 1 | vt 1CCB68? |  |
| 0010FD00 | 12 | thiscall 0 | straight-line, reads only | - | - | 1 | vt 1CCB68? |  |
| 001101B0 | 15 | thiscall 0 | straight-line, reads only | - | - | 1 | vt 1CCB68? |  |
| 00111BD0 | 50 | stdcall 8 | float math (x87 y, SSE n) | x87 | - | 2 |  |  |
| 00111C10 | 76 | thiscall 0 | straight-line, writes | - | this | 1 | vt 1D27C8? |  |
| 00111DE0 | 13 | thiscall 4 | setter (field or global) | - | this | 1 | vt 1D2788? |  |
| 001160D0 | 130 | stdcall 8 | loop (array / table scan) | - | - | 4 |  |  |
| 00117560 | 119 | thiscall 16 | float math (x87 y, SSE n) | x87 | ?,this | 1 | vt 1CDA20? |  |
| 00119C00 | 4 | thiscall 0 | getter (field or global) | - | - | 3 | vt 1D7BA0? |  |
| 00119C10 | 4 | thiscall 0 | getter (field or global) | - | - | 1 | vt 1D7BA0? |  |
| 0011ED70 | 13 | thiscall 4 | setter (field or global) | - | this | 4 | vt 1CB0F8? |  |
| 0011F120 | 156 | thiscall 0 | float math (x87 y, SSE n) | x87 | this | 1 | vt 1D8F20? |  |
| 0011F6F0 | 71 | stdcall 8 | loop (array / table scan) | - | ? | 2 |  |  |
| 0011F7A0 | 4 | thiscall 0 | getter (field or global) | - | - | 3 | vt 1CCCD8? |  |
| 00122240 | 191 | thiscall 4 | straight-line, writes | - | ? | 3 | vt 1DA350? |  |
| 001223B0 | 215 | thiscall 0 | loop (array / table scan) | - | this | 3 | vt 1D9118? |  |
| 00122490 | 351 | thiscall 4 | loop (array / table scan) | - | ?,global table,globals | 1 | vt 1DA2C0? |  |
| 001225F0 | 192 | thiscall 4 | loop (array / table scan) | - | ? | 1 |  |  |
| 00122B30 | 743 | thiscall 0 | float math (x87 y, SSE n) | x87 | ?,this | 1 | vt 1DA350? |  |
| 00122E20 | 563 | thiscall 0 | float math (x87 y, SSE n) | x87 | ?,this | 1 | vt 1DA350? |  |
| 00123410 | 67 | thiscall 0 | straight-line, reads only | - | - | 1 | vt 1DA350? |  |
| 00123B50 | 132 | thiscall 0 | loop (array / table scan) | - | ?,deref,this | 2 | vt 1DA350? |  |
| 00123BE0 | 150 | thiscall 4 | straight-line, writes | - | ? | 1 | vt 1DA350? |  |
| 00126CA0 | 377 | thiscall 0 | loop (array / table scan) | - | this | 2 | vt 1DA300? |  |
| 00126E20 | 573 | thiscall 0 | float math (x87 y, SSE n) | x87 | this | 1 | vt 1DA300? |  |
| 00127060 | 7 | thiscall 0 | getter (field or global) | - | - | 2 | vt 1DA350? |  |
| 00127070 | 7 | thiscall 0 | getter (field or global) | - | - | 8 | vt 1DA350? |  |
| 0012BDF0 | 23 | thiscall 0 | setter (field or global) | - | globals,this | 1 | vt 1DA350? |  |
| 0012CB40 | 241 | thiscall 8 | straight-line, writes | - | globals,this | 7 | vt 1DA350? |  |
| 0012DEA0 | 146 | thiscall 8 | linked-list walk (p = p->next) | - | - | 1 | vt 1DA350? |  |
| 001302B0 | 64 | thiscall 0 | loop (array / table scan) | - | global table | 2 | vt 1DA350? |  |
| 00130780 | 62 | thiscall 0 | straight-line, writes | - | globals,this | 1 | vt 1DA350? |  |
| 001308B0 | 29 | thiscall 0 | straight-line, writes | - | this | 2 | vt 1DA350? |  |
| 001308D0 | 705 | thiscall 0 | float math (x87 y, SSE n) | x87 | this | 1 | vt 1DA350? |  |
| 00130BA0 | 556 | thiscall 0 | float math (x87 y, SSE n) | x87 | ? | 1 | vt 1DA350? |  |
| 00132F60 | 66 | thiscall 0 | straight-line, writes | - | this | 8 | vt 1DA2C0? |  |
| 00133350 | 18 | thiscall 0 | straight-line, writes | - | this | 3 | vt 1D9118? |  |
| 00135710 | 136 | thiscall 12 | loop (array / table scan) | - | - | 2 | vt 1DE828? |  |
| 00135D00 | 233 | stdcall 8 | straight-line, writes | - | globals | 4 |  |  |
| 00137910 | 10 | thiscall 4 | setter (field or global) | - | this | 7 | vt 1CCA80? |  |
| 00137920 | 4 | thiscall 0 | getter (field or global) | - | - | 9 | vt 1DE828? |  |
| 001379F0 | 1663 | thiscall 0 | loop (array / table scan) | - | this | 1 | vt 1DEA60? |  |
| 00138100 | 387 | thiscall 0 | loop (array / table scan) | - | this | 1 | vt 1DEA60? |  |
| 00138290 | 648 | thiscall 0 | loop (array / table scan) | - | this | 1 | vt 1DEA60? |  |
| 0013A9D0 | 12 | cdecl | setter (field or global) | - | arg | 4 |  |  |
| 0013AA50 | 9 | cdecl | getter (field or global) | - | - | 1 |  |  |
| 0013AA60 | 12 | cdecl | setter (field or global) | - | arg | 7 |  |  |
| 0013AA70 | 12 | cdecl | setter (field or global) | - | arg | 9 |  |  |
| 0013B520 | 17 | cdecl | rep stos/movs (memset/memcpy inlined) | - | global table | 1 |  |  |
| 0013B5B0 | 49 | cdecl | straight-line, writes | - | arg | 2 |  |  |
| 0013B9E0 | 12 | cdecl | setter (field or global) | - | arg | 1 |  |  |
| 0013B9F0 | 19 | cdecl | straight-line, writes | - | arg | 1 |  |  |
| 0013BA10 | 12 | cdecl | setter (field or global) | - | arg | 6 |  |  |
| 0013BA20 | 12 | cdecl | setter (field or global) | - | arg | 4 |  |  |
| 0013BA30 | 12 | cdecl | setter (field or global) | - | arg | 4 |  |  |
| 0013BAF0 | 8 | cdecl | getter (field or global) | - | - | 1 |  |  |
| 0013BE70 | 22 | cdecl | rep stos/movs (memset/memcpy inlined) | - | global table | 1 |  |  |
| 0013BEA0 | 131 | cdecl | loop (array / table scan) | - | ? | 2 |  |  |
| 0013BF30 | 9 | cdecl | getter (field or global) | - | - | 15 |  |  |
| 0013C020 | 19 | cdecl | straight-line, writes | - | arg | 1 |  |  |
| 0013C040 | 36 | cdecl | straight-line, writes | - | arg | 4 |  |  |
| 0013C300 | 24 | cdecl | straight-line, writes | - | arg | 2 |  |  |
| 0013C450 | 11 | cdecl | setter (field or global) | - | globals | 1 |  |  |
| 0013C530 | 6 | cdecl | return constant | - | - | 1 |  |  |
| 0013C5C0 | 52 | cdecl | loop (array / table scan) | - | - | 1 |  |  |
| 0013C870 | 27 | cdecl | rep stos/movs (memset/memcpy inlined) | - | global table,globals | 2 |  |  |
| 0013C930 | 103 | cdecl | loop (array / table scan) | - | ? | 2 |  |  |
| 0013D4E0 | 100 | cdecl | straight-line, writes | - | ?,globals | 1 |  |  |
| 0013D940 | 47 | edx-only 0 | loop (array / table scan) | - | ? | 2 |  |  |
| 0013D970 | 197 | cdecl | loop (array / table scan) | - | - | 1 |  |  |
| 0013DA40 | 416 | cdecl | rep stos/movs (memset/memcpy inlined) | - | ?,arg | 2 |  |  |
| 0013DBE0 | 66 | custom(eax) 0 | rep stos/movs (memset/memcpy inlined) | - | ? | 1 |  |  |
| 0013DEE0 | 38 | cdecl | straight-line, writes | - | globals | 1 |  |  |
| 0013E4B0 | 50 | cdecl | straight-line, writes | - | globals | 1 |  |  |
| 0013E4F0 | 91 | cdecl | straight-line, writes | - | arg | 1 |  |  |
| 0013E550 | 52 | cdecl | loop (array / table scan) | - | - | 1 |  |  |
| 0013E730 | 32 | cdecl | straight-line, writes | - | arg | 1 |  |  |
| 0013F580 | 61 | cdecl | loop (array / table scan) | - | arg | 2 |  |  |
| 0013F5C0 | 202 | cdecl | straight-line, writes | - | arg | 1 |  |  |
| 0013F690 | 80 | cdecl | straight-line, writes | - | arg | 1 |  |  |
| 0013F6E0 | 341 | cdecl | straight-line, writes | - | ?,arg | 1 |  |  |
| 0013F840 | 58 | cdecl | straight-line, writes | - | arg | 1 |  |  |
| 0013F880 | 68 | cdecl | straight-line, writes | - | arg | 8 |  |  |
| 0013F8F0 | 12 | cdecl | setter (field or global) | - | arg | 1 |  |  |
| 0013F910 | 32 | cdecl | rep stos/movs (memset/memcpy inlined) | - | global table,globals | 1 |  |  |
| 0013F930 | 25 | cdecl | rep stos/movs (memset/memcpy inlined) | - | global table,globals | 1 |  |  |
| 0013FD30 | 8 | cdecl | getter (field or global) | - | - | 2 |  |  |
| 0013FD40 | 8 | cdecl | getter (field or global) | - | - | 1 |  |  |
| 0013FD50 | 8 | cdecl | getter (field or global) | - | - | 1 |  |  |
| 0013FE40 | 32 | cdecl | rep stos/movs (memset/memcpy inlined) | - | global table,globals | 1 |  |  |
| 0013FE60 | 25 | cdecl | rep stos/movs (memset/memcpy inlined) | - | global table,globals | 1 |  |  |
| 001401F0 | 53 | cdecl | loop (array / table scan) | - | - | 1 |  |  |
| 00140250 | 52 | cdecl | loop (array / table scan) | - | - | 1 |  |  |
| 00140290 | 93 | cdecl | straight-line, writes | - | arg | 1 |  |  |
| 00140DE0 | 46 | cdecl | loop (array / table scan) | - | - | 1 |  |  |
| 00141300 | 46 | cdecl | loop (array / table scan) | - | - | 1 |  |  |
| 00141330 | 74 | cdecl | straight-line, writes | - | arg | 1 |  |  |
| 00141980 | 58 | cdecl | loop (array / table scan) | - | arg | 1 |  |  |
| 001419C0 | 49 | cdecl | loop (array / table scan) | - | arg | 1 |  |  |
| 00141B50 | 6 | cdecl | return constant | - | - | 1 |  |  |
| 00141DB0 | 20 | cdecl | setter (field or global) | - | globals | 1 |  |  |
| 00141DD0 | 20 | cdecl | setter (field or global) | - | globals | 1 |  |  |
| 00141EA0 | 87 | cdecl | rep stos/movs (memset/memcpy inlined) | - | global table,globals | 1 |  |  |
| 00141F00 | 7 | cdecl | setter (field or global) | - | globals | 1 |  |  |
| 00141FE0 | 114 | cdecl | rep stos/movs (memset/memcpy inlined) | - | global table,globals | 1 |  |  |
| 001420D0 | 32 | cdecl | rep stos/movs (memset/memcpy inlined) | - | global table,globals | 1 |  |  |
| 001420F0 | 25 | cdecl | rep stos/movs (memset/memcpy inlined) | - | global table,globals | 1 |  |  |
| 00142810 | 25 | cdecl | straight-line, writes | - | arg | 1 |  |  |
| 00142830 | 8 | cdecl | getter (field or global) | - | - | 2 |  |  |
| 00142840 | 12 | cdecl | getter (field or global) | - | - | 6 |  |  |
| 00142850 | 8 | cdecl | getter (field or global) | - | - | 2 |  |  |
| 00142860 | 9 | cdecl | getter (field or global) | - | - | 5 |  |  |
| 00142870 | 93 | cdecl | straight-line, reads only | - | - | 1 |  |  |
| 001428D0 | 8 | cdecl | getter (field or global) | - | - | 4 |  |  |
| 001428E0 | 9 | cdecl | getter (field or global) | - | - | 1 |  |  |
| 001428F0 | 8 | cdecl | getter (field or global) | - | - | 1 |  |  |
| 00142900 | 8 | cdecl | getter (field or global) | - | - | 3 |  |  |
| 00142910 | 8 | cdecl | getter (field or global) | - | - | 1 |  |  |
| 00142920 | 8 | cdecl | getter (field or global) | - | - | 1 |  |  |
| 00142930 | 8 | cdecl | getter (field or global) | - | - | 4 |  |  |
| 00142940 | 101 | cdecl | straight-line, writes | - | arg | 1 |  |  |
| 001429B0 | 19 | cdecl | straight-line, writes | - | arg | 1 |  |  |
| 00142A20 | 11 | cdecl | getter (field or global) | - | - | 2 |  |  |
| 00142A30 | 11 | cdecl | getter (field or global) | - | - | 2 |  |  |
| 00142B40 | 81 | cdecl | loop (array / table scan) | - | ? | 1 |  |  |
| 00142EA0 | 25 | cdecl | straight-line, reads only | - | - | 1 |  |  |
| 00142EC0 | 40 | cdecl | straight-line, writes | - | arg | 1 |  |  |
| 00142EF0 | 6 | cdecl | straight-line, reads only | - | - | 1 |  |  |
| 00142F20 | 38 | cdecl | straight-line, writes | - | globals | 2 |  |  |
| 001431F0 | 70 | cdecl | rep stos/movs (memset/memcpy inlined) | - | global table,globals | 1 |  |  |
| 001434D0 | 19 | cdecl | setter (field or global) | - | globals | 14 |  |  |
| 001434F0 | 18 | cdecl | setter (field or global) | - | globals | 32 |  |  |
| 00143690 | 62 | cdecl | rep stos/movs (memset/memcpy inlined) | - | global table,globals | 1 |  |  |
| 001437F0 | 17 | cdecl | rep stos/movs (memset/memcpy inlined) | - | global table | 1 |  |  |
| 00143900 | 26 | cdecl | rep stos/movs (memset/memcpy inlined) | - | arg | 2 |  |  |
| 00143920 | 8 | cdecl | getter (field or global) | - | - | 8 +1 data |  |  |
| 00143930 | 55 | cdecl | straight-line, writes | - | arg | 1 |  |  |
| 00143970 | 55 | cdecl | straight-line, writes | - | arg | 1 |  |  |
| 001439B0 | 26 | cdecl | straight-line, writes | - | arg | 2 |  |  |
| 001439D0 | 22 | cdecl | straight-line, writes | - | arg | 1 |  |  |
| 001439F0 | 18 | cdecl | setter (field or global) | - | arg | 2 |  |  |
| 00143A10 | 8 | cdecl | getter (field or global) | - | - | 3 |  |  |
| 00143AC0 | 543 | cdecl | loop (array / table scan) | - | arg | 1 |  |  |
| 00143CE0 | 33 | cdecl | straight-line, reads only | - | - | 1 |  |  |
| 00144210 | 617 | custom(eax) 0 | loop (array / table scan) | - | arg | 1 |  |  |
| 00144480 | 39 | cdecl | straight-line, reads only | - | - | 1 |  |  |
| 00144670 | 333 | cdecl | loop (array / table scan) | - | arg | 1 |  |  |
| 00144AB0 | 39 | cdecl | straight-line, reads only | - | - | 1 |  |  |
| 00144B20 | 213 | cdecl | straight-line, writes | - | arg | 1 |  |  |
| 00144DE0 | 21 | cdecl | straight-line, reads only | - | - | 1 |  |  |
| 00144E00 | 349 | cdecl | loop (array / table scan) | - | arg | 1 |  |  |
| 00144F60 | 684 | cdecl | loop (array / table scan) | - | arg | 1 |  |  |
| 00145210 | 815 | cdecl | loop (array / table scan) | - | arg | 1 |  |  |
| 00145571 | 20 | stdcall 4 | straight-line, writes | - | arg | 5 |  |  |
| 0014D080 | 5 | stdcall 4 | return constant | - | - | 6 +14 data |  |  |
| 0014D4B0 | 7 | thiscall 0 | constructor/destructor (stores a vtable, leaf) | - | this | 2 | vt 1E10E8? |  |
| 0014D9B0 | 15 | stdcall 4 | setter (field or global) | - | globals | 1 |  |  |
| 0014D9C0 | 11 | cdecl | setter (field or global) | - | globals | 1 |  |  |
| 0014DA30 | 258 | fastcall 0 | float math (x87 n, SSE y) | SSE | global table | 1 | obj 264C60 |  |
| 0014DB40 | 46 | custom(ebx,esi,edi) 0 | float math (x87 y, SSE n) | x87 | - | 3 |  |  |
| 0014E4F0 | 76 | custom(eax) 0 | straight-line, reads only | - | - | 3 |  |  |
| 0014E540 | 60 | custom(eax) 0 | straight-line, reads only | - | - | 1 |  |  |
| 0014E730 | 724 | thiscall 16 | loop (array / table scan) | - | ?,arg,global table | 1 | vt 1E0F00? |  |
| 0014EA40 | 120 | thiscall 12 | loop (array / table scan) | - | this | 4 | vt 1E12B8? |  |
| 0014EAC0 | 351 | stdcall 16 | loop (array / table scan) | - | ?,arg | 5 |  |  |
| 0014EC20 | 547 | stdcall 16 | loop (array / table scan) | - | ?,arg | 3 |  |  |
| 0014FD70 | 42 | cdecl | rep stos/movs (memset/memcpy inlined) | - | global table | 1 |  |  |
| 001509D0 | 31 | custom(eax) 0 | straight-line, reads only | - | - | 1 | vt 1E0F00? |  |
| 00150BB0 | 70 | stdcall 4 | rep stos/movs (memset/memcpy inlined) | - | ? | 1 |  |  |
| 00150EA0 | 50 | cdecl | rep stos/movs (memset/memcpy inlined) | - | ? | 3 |  |  |
| 00150F70 | 43 | cdecl | calls decompiled functions | - | globals | 1 |  |  |
| 00151130 | 45 | stdcall 4 | straight-line, writes | - | globals | 1 |  |  |
| 00151DD0 | 654 | stdcall 16 | rep stos/movs (memset/memcpy inlined) | x87 | ?,arg | 0 +1 data |  |  |
| 00152060 | 173 | stdcall 12 | rep stos/movs (memset/memcpy inlined) | - | ?,arg,global table | 0 +1 data |  |  |
| 00152110 | 57 | stdcall 4 | rep stos/movs (memset/memcpy inlined) | - | arg,deref | 0 +1 data |  |  |
| 001523D0 | 150 | thiscall 12 | loop (array / table scan) | - | arg | 2 | vt 1E1298? |  |
| 00152470 | 351 | stdcall 16 | loop (array / table scan) | - | ?,arg | 1 |  |  |
| 00152690 | 7 | thiscall 0 | constructor/destructor (stores a vtable, leaf) | - | this | 3 | vt 1E1290? |  |
| 00153180 | 85 | cdecl | float math (x87 n, SSE y) | SSE | - | 1 |  |  |
| 00153A90 | 220 | thiscall 0 | float math (x87 y, SSE n) | x87 | globals | 2 | vt 1E0F00? |  |
| 00153B70 | 223 | thiscall 0 | float math (x87 n, SSE y) | SSE | - | 2 | vt 1E0F00? |  |
| 00153D00 | 166 | thiscall 0 | float math (x87 n, SSE y) | SSE | - | 3 | vt 1E0F00? |  |
| 00154250 | 73 | thiscall 0 | straight-line, writes | - | this | 2 | vt 1E0F00? |  |
| 00154900 | 48 | stdcall 8 | straight-line, reads only | - | - | 2 |  |  |
| 00154930 | 53 | stdcall 4 | loop (array / table scan) | - | - | 3 |  |  |
| 00154970 | 35 | stdcall 4 | loop (array / table scan) | - | - | 1 |  |  |
| 00154C10 | 7 | cdecl | getter (field or global) | - | - | 2 |  |  |
| 00154C20 | 15 | thiscall 0 | straight-line, writes | - | this | 4 | vt 1E0F00? |  |
| 00154E40 | 44 | stdcall 4 | calls decompiled functions | - | globals | 1 |  |  |
| 00154EE0 | 155 | stdcall 4 | rep stos/movs (memset/memcpy inlined) | - | ?,globals | 10 |  |  |
| 00154F80 | 73 | stdcall 4 | loop (array / table scan) | - | *global | 11 |  |  |
| 00156050 | 107 | stdcall 4 | float math (x87 y, SSE n) | x87 | - | 3 |  |  |
| 001560C0 | 81 | stdcall 4 | float math (x87 y, SSE n) | x87 | - | 12 |  |  |
| 00156120 | 103 | fastcall 0 | x87 transcendental / SSE estimate | SSE (rcpss) | this | 8 | obj 264CA4 |  |
| 00156190 | 483 | stdcall 12 | loop (array / table scan) | - | arg | 2 |  |  |
| 001563A0 | 204 | stdcall 4 | loop (array / table scan) | - | - | 3 |  |  |
| 00157680 | 105 | thiscall 0 | rep stos/movs (memset/memcpy inlined) | - | this | 1 | vt 1E141C? |  |
| 00157960 | 52 | stdcall 4 | calls decompiled functions | - | arg | 0 +1 data |  |  |
| 00157E20 | 87 | custom(eax,ebx) 0 | straight-line, writes | - | this | 1 | vt 1E1498? |  |
| 00157E80 | 122 | custom(esi) 0 | loop (array / table scan) | - | - | 3 | vt 1E1498? |  |
| 00157F10 | 5 | stdcall 8 | return constant | - | - | 6 +1 data |  |  |
| 00157F30 | 3 | stdcall 12 | empty (ret / ret n) | - | - | 1 +2 data |  |  |
| 00157F40 | 7 | thiscall 0 | constructor/destructor (stores a vtable, leaf) | - | this | 2 | vt 1E1478? |  |
| 001589D0 | 96 | thiscall 0 | rep stos/movs (memset/memcpy inlined) | - | this | 3 | vt 1E14D8? |  |
| 00158A70 | 7 | thiscall 0 | constructor/destructor (stores a vtable, leaf) | - | this | 1 | vt 1E14D8? |  |
| 00158DF0 | 64 | cdecl | float math (x87 n, SSE y) | SSE | arg | 2 |  |  |
| 00158EF0 | 7 | thiscall 0 | constructor/destructor (stores a vtable, leaf) | - | this | 1 | vt 1E1598? |  |
| 00159E90 | 155 | stdcall 8 | rep stos/movs (memset/memcpy inlined) | - | ?,globals | 8 |  |  |
| 00159F30 | 73 | stdcall 8 | loop (array / table scan) | - | *global | 8 |  |  |
| 0015A170 | 73 | fastcall 8 | float math (x87 n, SSE y) | SSE | - | 1 | vt 1E141C? |  |
| 0015A3A0 | 144 | fastcall 16 | float math (x87 n, SSE y) | SSE | this | 1 | vt 1E144C? |  |
| 0015A430 | 160 | fastcall 16 | float math (x87 n, SSE y) | SSE | this | 1 | vt 1E144C? |  |
| 0015A4D0 | 132 | fastcall 16 | float math (x87 n, SSE y) | SSE | this | 1 | vt 1E144C? |  |
| 0015A6A0 | 115 | fastcall 8 | float math (x87 n, SSE y) | SSE | this | 2 | vt 1E144C? |  |
| 0015A720 | 131 | fastcall 8 | float math (x87 n, SSE y) | SSE | this | 3 | vt 1E144C? |  |
| 0015A7B0 | 91 | fastcall 8 | float math (x87 n, SSE y) | SSE | this | 2 | vt 1E144C? |  |
| 0015A810 | 103 | fastcall 8 | float math (x87 n, SSE y) | SSE | this | 2 | vt 1E144C? |  |
| 0015AAC0 | 38 | fastcall 4 | float math (x87 n, SSE y) | SSE | this | 1 | vt 1E1498? |  |
| 0015AAF0 | 82 | fastcall 0 | float math (x87 n, SSE y) | SSE | this | 2 | vt 1E1498? |  |
| 0015AB50 | 160 | fastcall 4 | loop (array / table scan) | - | this | 3 | vt 1E1498? |  |
| 0015ABF0 | 70 | fastcall 0 | loop (array / table scan) | - | this | 2 | vt 1E1498? |  |
| 0015AC40 | 194 | fastcall 4 | x87 transcendental / SSE estimate | SSE (rcpss) | *global | 2 | vt 1E1498? |  |
| 0015B050 | 83 | custom(eax,ebx) 0 | straight-line, writes | - | this | 1 | vt 1E14B8? |  |
| 0015B770 | 76 | cdecl | float math (x87 n, SSE y) | SSE | - | 1 |  |  |
| 0015B7C0 | 80 | cdecl | float math (x87 n, SSE y) | SSE | - | 1 |  |  |
| 0015B810 | 75 | cdecl | float math (x87 n, SSE y) | SSE | arg | 1 |  |  |
| 0015B860 | 76 | cdecl | float math (x87 n, SSE y) | SSE | arg | 2 |  |  |
| 0015B9E0 | 132 | cdecl | float math (x87 n, SSE y) | SSE | - | 1 |  |  |
| 0015BA70 | 136 | cdecl | float math (x87 n, SSE y) | SSE | - | 2 |  |  |
| 0015BB00 | 138 | cdecl | float math (x87 n, SSE y) | SSE | - | 2 |  |  |
| 0015BB90 | 142 | cdecl | float math (x87 n, SSE y) | SSE | - | 1 |  |  |
| 0015BE30 | 251 | cdecl | float math (x87 n, SSE y) | SSE | - | 1 |  |  |
| 0015BF30 | 263 | cdecl | float math (x87 n, SSE y) | SSE | - | 2 |  |  |
| 0015C280 | 844 | fastcall 4 | float math (x87 n, SSE y) | SSE | this | 3 | vt 1E1610? |  |
| 0015CBF0 | 330 | cdecl | float math (x87 n, SSE y) | SSE | arg | 1 |  |  |
| 0015CD40 | 210 | cdecl | float math (x87 n, SSE y) | SSE | arg | 1 |  |  |
| 0015CEC0 | 191 | cdecl | float math (x87 n, SSE y) | SSE | arg | 1 |  |  |
| 0015CF80 | 120 | cdecl | float math (x87 n, SSE y) | SSE | arg | 1 |  |  |
| 0015D0A0 | 81 | cdecl | float math (x87 n, SSE y) | SSE | arg | 1 |  |  |
| 0015D100 | 192 | cdecl | x87 transcendental / SSE estimate | SSE (rsqrtss) | arg | 4 |  |  |
| 0015D3F0 | 83 | thiscall 0 | straight-line, reads only | - | - | 1 |  |  |
| 0015D450 | 1277 | stdcall 24 | float math (x87 y, SSE n) | x87 | arg | 2 |  |  |
| 0015DC20 | 76 | thiscall 0 | straight-line, reads only | - | - | 1 |  |  |
| 0015DC70 | 42 | custom(eax) 0 | straight-line, reads only | - | - | 67 |  |  |
| 0015DCA0 | 63 | custom(eax,ebx,edi) 0 | loop (array / table scan) | - | ? | 30 |  |  |
| 0015F0F0 | 152 | stdcall 16 | rep stos/movs (memset/memcpy inlined) | x87/SSE | ?,arg,deref | 2 |  |  |
| 0015F190 | 20 | thiscall 0 | constructor/destructor (stores a vtable, leaf) | - | this | 1 | vt 1E1798? |  |
| 0015F1C0 | 20 | thiscall 0 | constructor/destructor (stores a vtable, leaf) | - | this | 1 | vt 1E17BC? |  |
| 0015F3C0 | 9 | stdcall 4 | setter (field or global) | - | globals | 1 |  |  |
| 0015F3D0 | 29 | fastcall 0 | straight-line, writes | - | this | 2 | vt 1E1798? |  |
| 0015F3F0 | 92 | fastcall 4 | float math (x87 n, SSE y) | SSE | edx | 2 | vt 1E1798? |  |
| 0015F600 | 7 | fastcall 0 | float math (x87 n, SSE y) | SSE | this | 1 | vt 1E17E0? |  |
| 0015F610 | 19 | fastcall 0 | float math (x87 n, SSE y) | SSE | this | 1 | vt 1E17E0? |  |
| 0015F630 | 114 | fastcall 0 | straight-line, writes | - | this | 2 | vt 1E17E0? |  |
| 0015F6B0 | 119 | fastcall 4 | float math (x87 n, SSE y) | SSE | edx | 2 | vt 1E17E0? |  |
| 0015F9A0 | 43 | stdcall 4 | calls decompiled functions | - | globals | 1 |  |  |
| 0015FA10 | 6 | cdecl | getter (field or global) | - | - | 1 |  |  |
| 0015FA20 | 3 | cdecl | getter (field or global) | - | - | 1 |  |  |
| 0015FA30 | 37 | cdecl | rep stos/movs (memset/memcpy inlined) | - | - | 2 |  |  |
| 00160020 | 35 | thiscall 0 | straight-line, reads only | - | - | 1 |  |  |
| 00160050 | 47 | thiscall 0 | straight-line, reads only | - | - | 1 | vt 1E1900? |  |
| 00160110 | 43 | cdecl | rep stos/movs (memset/memcpy inlined) | - | arg | 1 |  |  |
| 00160140 | 67 | cdecl | rep stos/movs (memset/memcpy inlined) | - | arg | 1 |  |  |
| 001606A0 | 53 | cdecl | rep stos/movs (memset/memcpy inlined) | - | arg | 3 |  |  |
| 00160830 | 48 | cdecl | rep stos/movs (memset/memcpy inlined) | - | arg | 3 |  |  |
| 00160AA0 | 53 | thiscall 12 | loop (array / table scan) | - | arg,this | 5 | vt 1E1900? |  |
| 00161C90 | 58 | stdcall 12 | straight-line, writes | - | arg | 1 |  |  |
| 00161CD0 | 86 | stdcall 16 | straight-line, writes | - | arg | 1 |  |  |
| 00162990 | 43 | stdcall 8 | rep stos/movs (memset/memcpy inlined) | - | arg | 0 +1 data |  |  |
| 00162A00 | 19 | thiscall 0 | straight-line, reads only | - | - | 1 | vt 1E1968? |  |
| 00163D80 | 33 | thiscall 0 | straight-line, reads only | - | - | 1 | vt 1E19E0? |  |
| 00163E40 | 41 | cdecl | rep stos/movs (memset/memcpy inlined) | - | arg | 1 |  |  |
| 00163E70 | 62 | cdecl | rep stos/movs (memset/memcpy inlined) | - | arg | 1 |  |  |
| 00164150 | 31 | thiscall 4 | straight-line, writes | - | arg | 5 | vt 1E19E0? |  |
| 001641B0 | 48 | cdecl | rep stos/movs (memset/memcpy inlined) | - | arg | 3 |  |  |
| 00164750 | 46 | cdecl | rep stos/movs (memset/memcpy inlined) | - | arg | 2 |  |  |
| 00164880 | 74 | thiscall 12 | rep stos/movs (memset/memcpy inlined) | - | ?,arg | 1 | vt 1E19E0? |  |
| 00165350 | 40 | stdcall 8 | rep stos/movs (memset/memcpy inlined) | - | arg | 0 +1 data |  |  |
| 00165420 | 48 | stdcall 8 | rep stos/movs (memset/memcpy inlined) | - | arg | 0 +1 data |  |  |
| 001655A0 | 58 | stdcall 8 | straight-line, writes | - | arg | 1 |  |  |
| 001656D0 | 777 | stdcall 4 | rep stos/movs (memset/memcpy inlined) | - | ?,arg | 1 |  |  |
| 001659E0 | 197 | stdcall 4 | loop (array / table scan) | - | ?,arg | 1 |  |  |
| 00165AB0 | 439 | stdcall 4 | rep stos/movs (memset/memcpy inlined) | - | ?,arg | 1 |  |  |
| 00166020 | 64 | stdcall 8 | rep stos/movs (memset/memcpy inlined) | - | arg | 0 +1 data |  |  |
| 001676B0 | 569 | stdcall 12 | linked-list walk (p = p->next) | - | arg | 0 +1 data |  |  |
| 0016A540 | 33 | cdecl | loop (array / table scan) | - | arg | 2 |  |  |
| 0016B840 | 86 | stdcall 8 | straight-line, writes | - | arg | 4 |  |  |
| 0016B8A0 | 42 | stdcall 8 | straight-line, writes | - | arg | 1 |  |  |
| 0016BA70 | 33 | thiscall 0 | straight-line, reads only | - | - | 1 | vt 1E3B90? |  |
| 0016C5D0 | 70 | stdcall 8 | straight-line, writes | - | arg | 0 +1 data |  |  |
| 0016C620 | 43 | cdecl | rep stos/movs (memset/memcpy inlined) | - | arg | 1 |  |  |
| 0016C650 | 67 | cdecl | rep stos/movs (memset/memcpy inlined) | - | arg | 1 |  |  |
| 0016CF30 | 49 | cdecl | rep stos/movs (memset/memcpy inlined) | - | arg | 1 |  |  |
| 0016CFB0 | 53 | cdecl | rep stos/movs (memset/memcpy inlined) | - | arg | 3 |  |  |
| 0016E390 | 48 | cdecl | rep stos/movs (memset/memcpy inlined) | - | arg | 3 |  |  |
| 0016FE20 | 86 | stdcall 8 | straight-line, writes | - | arg | 5 |  |  |
| 0016FE80 | 42 | stdcall 8 | straight-line, writes | - | arg | 1 |  |  |
| 00170D10 | 70 | stdcall 8 | straight-line, writes | - | arg | 0 +1 data |  |  |
| 00172AD0 | 67 | stdcall 8 | rep stos/movs (memset/memcpy inlined) | - | arg | 0 +1 data |  |  |
| 00172B20 | 45 | stdcall 8 | rep stos/movs (memset/memcpy inlined) | - | arg | 0 +1 data |  |  |
| 00174CB0 | 186 | stdcall 12 | calls decompiled functions | - | ? | 0 +1 data |  |  |
| 00175070 | 245 | stdcall 8 | rep stos/movs (memset/memcpy inlined) | - | ?,global table | 0 +1 data |  |  |
| 001751B0 | 160 | stdcall 4 | rep stos/movs (memset/memcpy inlined) | - | ? | 0 +1 data |  |  |
| 001754C0 | 543 | stdcall 20 | rep stos/movs (memset/memcpy inlined) | - | ?,arg | 2 |  |  |
| 00179B60 | 30 | cdecl | loop (array / table scan) | - | arg | 6 |  |  |
| 0017AB10 | 40 | cdecl | loop (array / table scan) | - | arg | 6 |  |  |
| 0017AB40 | 37 | cdecl | loop (array / table scan) | - | arg | 16 |  |  |
| 0017ABC0 | 35 | cdecl | loop (array / table scan) | - | arg | 12 |  |  |
| 00186950 | 49 | fastcall 4 | float math (x87 n, SSE y) | SSE | this | 8 | obj 264C70 |  |
| 00186990 | 67 | fastcall 8 | float math (x87 n, SSE y) | SSE | this | 2 | obj 264C60 |  |
| 001869E0 | 28 | edx-only 0 | float math (x87 n, SSE y) | SSE | - | 14 |  |  |
| 00186A30 | 96 | fastcall 0 | x87 transcendental / SSE estimate | SSE (rcpss) | this | 6 | obj 264D54 |  |
| 00186A90 | 21 | cdecl | x87 transcendental / SSE estimate | x87/SSE (rcpss) | globals | 10 |  |  |
| 00186AB0 | 31 | cdecl | x87 transcendental / SSE estimate | x87 (f2xm1,frndint,fscale,fyl2x) | - | 2 |  |  |
| 00186AD0 | 167 | fastcall 8 | x87 transcendental / SSE estimate | SSE (rsqrtss) | this | 1 | vt 1E1498? |  |
| 0018C940 | 11 | cdecl | atexit destructor of a global | - | globals | 0 |  |  |
| 0018C960 | 11 | cdecl | atexit destructor of a global | - | globals | 0 |  |  |
| 0018C970 | 11 | cdecl | atexit destructor of a global | - | globals | 0 |  |  |
| 0018C980 | 11 | cdecl | atexit destructor of a global | - | globals | 0 |  |  |
| 0018C990 | 11 | cdecl | atexit destructor of a global | - | globals | 0 |  |  |
| 0018C9A0 | 11 | cdecl | atexit destructor of a global | - | globals | 0 |  |  |
| 0018C9B0 | 11 | cdecl | atexit destructor of a global | - | globals | 0 |  |  |
| 0018C9C0 | 11 | cdecl | atexit destructor of a global | - | globals | 0 |  |  |
| 0018C9D0 | 1 | cdecl | empty (ret / ret n) | - | - | 0 |  |  |
| 0018C9E0 | 1 | cdecl | empty (ret / ret n) | - | - | 0 |  |  |
| 0018C9F0 | 1 | cdecl | empty (ret / ret n) | - | - | 0 |  |  |
| 0018CA00 | 1 | cdecl | empty (ret / ret n) | - | - | 0 |  |  |
| 0018CA50 | 11 | cdecl | atexit destructor of a global | - | globals | 0 |  |  |
| 0018CA80 | 11 | cdecl | atexit destructor of a global | - | globals | 0 |  |  |
| 0018CA90 | 1 | cdecl | empty (ret / ret n) | - | - | 0 |  |  |
| 0018CAA0 | 19 | cdecl | atexit destructor of a global | - | - | 0 |  |  |
| 0018CAC0 | 11 | cdecl | atexit destructor of a global | - | globals | 0 |  |  |
| 0018CAD0 | 1 | cdecl | empty (ret / ret n) | - | - | 0 |  |  |
| 0018CAE0 | 11 | cdecl | atexit destructor of a global | - | globals | 0 |  |  |
| 0018CB10 | 11 | cdecl | atexit destructor of a global | - | globals | 0 |  |  |
| 0018CB20 | 11 | cdecl | atexit destructor of a global | - | globals | 0 |  |  |
