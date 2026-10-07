# M12: The progress file — Design

- **Date:** 2026-10-06
- **Status:** Accepted for implementation. The controller took the decisions under the user's standing instruction to finish the project autonomously.
- **Parent specs:**
  - the umbrella, `2026-10-01-jsrf-decomp-architecture-design.md` §11 ("Ongoing: game decomp");
  - M9 (the portable core, footprints, the portable check), M10 (the seams, the comparison rules) and M11 (kernel services, lockstep-only rows, the stack scrub). M12 follows all three unchanged.
- **Starting point:** M11 is merged.
  - 104 of the 4,628 game functions in `functions.csv` are replaced, and 32 library functions.
  - Every game function whose callees are all decompiled (the bottom-up frontier) is a leaf of the game's own code.
- **Survey:** `docs/superpowers/notes/2026-10-06-m12-frontier-survey.md`. It covers the frontier's makeup, the classes, the code Ghidra has no function for, and three candidate scopes.

## 1. Goal and exit criteria

**Goal.** Decompile game code at the rate the rest of the project needs, and close the first whole source file of the game.

So far each milestone took one subsystem of library-like code, a few dozen functions. About 4,500 game functions remain. They are mostly methods of game classes, with unknown layouts. So M12 does two things:
- it builds the tools a milestone needs to work through a whole source file at a time: a committed call graph, the functions Ghidra never defined, bindings and footprints for methods, rules for short functions and exception frames, and per-area row tables that let batches proceed in parallel;
- it uses them on the file the survey calls S1, 0x00038000-0x00040540. S1 holds the game-progress object at 0x001EFFB0 (unlocks, collectibles and records: what a save holds), the object at 0x002314B0, the title's data loaders and the talk-event loader.

**Exit criteria.**
1. **The call graph (M12-D1, D2).**
   - `ExportSymbols.java` writes `symbols/calls.csv` and `symbols/discovered_functions.csv`, both deterministic.
   - `validate_symbols.py` checks both.
   - `tools/decomp_frontier.py` prints the frontier and the bottom-up layers under M12's policies, and names each blocked function's blocker. It has unit tests.
   - `decomp_progress` counts discovered functions in its denominator.
2. **Bindings and rules (M12-D4 to D9, D13).** Each of these exists and has unit tests:
   - the thiscall binding;
   - the register-keeping entry;
   - rows that patch a short function through its padding;
   - the footprint templates;
   - the exception-frame rule;
   - per-area row tables;
   - `_atol`.
3. **S1.** Every function in 0x00038000-0x00040540 that `decomp_frontier.py` reports closable under M12's policies is decompiled. The survey estimates 152 of the window's 187. Each has unit tests and a row.
   - The rest are listed in the area's README with their blockers: the virtual-call registry, the media loader, file I/O, or a register convention with no binding.
4. **Verification in the game.**
   - Every-call A/B compares each S1 row that `new_game.txt` or the save scripts reach, with no difference.
   - `integration_diff` matches the pristine hash log with every replacement on.
   - `integration_save` passes.
   - The rows no script reaches are listed with their unit tests.
5. **Builds and docs.**
   - Both Windows presets and x64 build warning-free, and all their tests pass.
   - `scripts/portable_check.sh` passes.
   - AGENTS, README and the umbrella give the milestone's status.

## 2. Decisions

| # | Decision | Rationale |
|---|---|---|
| M12-D1 | **The call graph is committed.** `ExportSymbols.java` writes `symbols/calls.csv` (`site,caller,target,kind,detail`), one row per site:<br>- `call` and `tail`: direct calls and jumps out of the caller;<br>- `vcall`: a computed call through `[reg+disp]` (detail: the slot offset);<br>- `indirect`: any other computed call;<br>- `import`: a call through the kernel thunk table;<br>- `data`: an aligned dword in a data block whose value is an instruction start (detail `vtable` or `table`);<br>- `imm`: an instruction operand equal to an instruction start that is not a call or jump.<br><br>It has no names, so a rename never changes it. Rows are sorted by (site, kind, target), never taken from hash containers, and addresses use the existing `hex8`. Instructions are read from the executable blocks in address order; data is read straight from memory, not from Ghidra's typed references (survey §1.2). | The frontier was computed by a scratch script that missed every call from code Ghidra has no function for (9,861 calls). A committed export makes the frontier reproducible for both tools and every session. |
| M12-D2 | **The functions Ghidra never defined are discovered read-only.** The export also writes `symbols/discovered_functions.csv` (`address,size,section,origin,evidence`) for each entry point that lies in no Ghidra function and that a `call` row targets, or a `data` or `imm` row whose target is 16-byte aligned (MSVC aligns function entries; switch-case labels rarely are). A `tail` target is not a candidate on its own. `origin` is `game` unless `library_overrides.csv` names the address; `evidence` is the first row that targeted it (`call@`, `data@` or `imm@` and its site). The entry must also sit at a function boundary: the first instruction after a `RET`, a `JMP`, alignment padding, or a switch table Ghidra defined (MSVC puts a function's jump tables after its last instruction).<br><br>Its extent comes from following the existing instructions' flows from the entry (fall-through, branches, jumps that stay in code no function owns) until every path returns or leaves. Its size runs to the end of the last instruction reached. A switch table's code (an `indirect` jump whose targets are `data` rows inside the extent) belongs to its function.<br><br>A candidate inside an earlier candidate's body is inner code, not an entry. The Ghidra project is not changed. `decomp_progress` counts discovered functions by their `origin`. Rows may name them, and `validate_symbols.py` checks that no two functions overlap. | About a third of the game's code (some 2,000 entry points and 393 KB) has no function row, so the progress denominator is short and the frontier misses callers. Creating the functions in the user's Ghidra project would be simpler, but it changes the project. The read-only route gives the same rows and leaves that choice to the user. |
| M12-D3 | **The frontier's policies.** `tools/decomp_frontier.py` reads `functions.csv`, `discovered_functions.csv`, `calls.csv`, `library_overrides.csv` and the row tables. A game function is closable when every callee is decompiled game code, a portable library function, or an M11-D6 mapped CRT helper. Three refinements:<br>- a self-call counts as done;<br>- a `tail` to a done function counts as done, so thunks follow their targets;<br>- an exception frame (an `fs:[0]` registration) does not block (M12-D7).<br><br>A `vcall` or `indirect` call blocks, until the address-to-function registry exists. `--layers` prints the bottom-up layers, and `--window <lo>-<hi>` restricts the output to one area. | One tool decides what a milestone may take, so plans and reviews argue from its output. |
| M12-D4 | **Thiscall gets a binding.** `JSRF_REPLACE_THISCALL(address, function, bytes)` binds a portable `R function(Self* self, A... a)` to a `__thiscall` original. The entry is `R __fastcall entry(Self* self, uint32_t unused_edx, A... a)`: MSVC's fastcall, with a dummy second register parameter, has thiscall's layout (`this` in ECX, the rest on the stack, the callee pops). A/B runs the original through `call_guest_regs` with ECX set.<br><br>A thiscall method with no stack arguments keeps using `JSRF_REPLACE_FASTCALL` of `f(Self* self)`, as M9 does. | 255 frontier methods pop stack arguments. A portable function stays a plain function, as M9-D3 wants. |
| M12-D5 | **A function under 5 bytes is patched through its padding.** A row's bytes may run past the function's end into the alignment padding after it: `90`, `CC`, or MSVC's padding jump `EB xx` with its filler, up to the next 16-byte boundary. The JMP needs 5 bytes, and the padding is never executed and never referenced.<br><br>The table test checks every such row against `functions.csv` (or `discovered_functions.csv`): the bytes past the function's size must be padding. | 23 game functions are shorter than 5 bytes, among them the root class's empty virtuals with 1,750 and 762 data references. They cannot be inlined into callers they do not have. |
| M12-D6 | **Footprint templates.** `footprints::object_at_ecx<Size>` (the `Size` bytes at ECX), `bytes_at_ecx<Offset, Size>`, `object_at_argument<Index, Size>` and `bytes_at_argument<Index, Offset, Size>`, each with a unit test. The common shapes need no hand-written footprint.<br><br>A method of an object that lies wholly inside the game globals A/B already compares (0x001EB760-0x0027E074) takes `object_at_ecx` all the same. The footprint then repeats regions A/B compares anyway, but the row's claim stays checkable if the object moves. | 199 frontier functions write only through `this`, and 112 only through an argument pointer. |
| M12-D7 | **C++ exception frames are not decompiled.** Decompiled code does not register the MSVC exception frame (`push -1; push handler; push fs:[0]; mov fs:[0], esp`) and does not keep its state counter. That is exact unless an exception unwinds through the function. The game throws only through `_CxxThrowException` (0x0017D5F9), for range errors that a correct run never hits (CRT survey). So a decompiled function's path to a throw calls `game::unreachable` (M11-D4) with the thrown type's name.<br><br>Code that catches exceptions (a `catch` funclet that runs) is not decompiled until a milestone maps C++ exceptions. | The frame changes only the guest stack and the TIB's exception list, which the stack scrub and the hash exclusions already cover. 614 game functions have such a frame; most of them only destroy locals on unwind. |
| M12-D8 | **Classes become Xbox-layout structs in their area.** Each object M12 touches gets a struct in its area's header, with these rules:<br>- a field is named for what the code does with it;<br>- a field no decompiled code reads or writes is padding (`uint8_t unknown_0x0124[0x10]`);<br>- every field the code uses has a `static_assert` on its offset;<br>- the object's size is asserted when its constructor or its allocation shows it.<br><br>Methods are free functions `name(Self* self, ...)` in the area's namespace. A function the linker folded (identical COMDAT folding: one body serving unrelated classes, such as `mov eax,[ecx+4]; ret`) is named for its shape (`read_dword_at_4`) and lives in `game/src/common/`. Global objects are reached through `game::global<T>(address)`. | The game's names are unknown, and layouts are learned function by function. Named-by-use fields keep the code readable, padding keeps it honest, and the asserts make every offset checkable. |
| M12-D9 | **Rows live in per-area tables.** `game::replacements()` concatenates the area tables (`game/hybrid/src/rows/*.cpp`, one function each, in a fixed order). The table test counts rows per area. | Batches in different areas then touch different files, so they can run in parallel and merge without conflicts. |
| M12-D10 | **Batches may run in parallel.** The plan splits S1 into batches by class and layer. Batches in the same layer, and in different classes, may run in parallel: each is an `sdd-implementer` subagent in its own git worktree, following the plan's task text and AGENTS' decompiling workflow (test first). The main session:<br>- writes each batch's brief from the frontier tool and the survey;<br>- merges the batches in layer order;<br>- runs every-call A/B on the merged result, then the hash compare;<br>- commits.<br><br>Every milestone still ends with one whole-branch review by `sdd-reviewer` on the strongest model. | At an hour per function, inline work would take years. Parallel batches over independent classes keep each function's review honest: unit tests, A/B and the hash compare check each one the same way. |
| M12-D11 | **`_atol` is mapped.** The CRT's `_atol` (0x0017C6EB) becomes `game::crt::atol`, decompiled bit for bit like M11's CRT front end. It skips whitespace (`isspace` in the C locale), takes an optional sign, reads digits, and wraps on overflow as the original's 32-bit multiply-add does. A row and unit tests come with it. | Some S1 loaders parse numbers from text with it. `std::atol` is undefined on overflow and depends on the locale. |
| M12-D12 | **Register-argument functions wait.** A function whose inputs arrive in EAX, EBX, ESI, EDI or EBP (survey §2.1; S1 has 0x00038530, which takes EAX) gets no binding in M12. It stays original, and its callers wait with it. | One function in S1 does not justify a hand-written naked entry per signature. A later milestone builds the binding when there are enough of them. |
| M12-D13 | **Every row's entry gives the caller back its registers.** The JMP over a row goes to a stub the host writes for it (`host/patch/register_keeper.*`): it pushes ECX and EDX (and EAX when the row's result is not in EAX: none, or a float in ST0), copies the row's stack argument dwords, calls the row's entry (through the deterministic guest-entry stub when there is one), zeroes its own return address on the stack (in its slot, and in the slot the guest-entry stub copies it to when the callee pops arguments), restores the registers and returns with the convention's `RET n`. A row whose result is 64 bits keeps the callee's EDX. Each row knows its stack dwords from its type (`Replacement::stack_dwords`).<br><br>Found by every-call A/B (Task 4): 0x0003CA20 keeps its character code in EDX across its call to 0x0003C730, which touches only EAX, and passes it on to 0x0003C790; under A/B the original 0x0003CA20 called the replaced 0x0003C730 and lost it. A scan of the rows' call sites finds more callers that read ECX or EDX after a call (0x00043700's store CL and DL). | The game was built with whole-program optimization, which lets a caller keep a value in a register its callee is known not to touch. A C++ entry may change ECX and EDX, and so do the guest-entry stub and the A/B entries: with `--stack-scrub` every row goes through its A/B entry, so the pristine reference run lost the registers too, and the hash compare could not see it. Keeping them is always safe: a caller relies only on registers its callee leaves alone. EAX is kept for the same reason when the row's result is not in it (the final review found no caller that reads EAX after a void call, and none can see it once kept). |

## 3. Layout

```
symbols/calls.csv                  the call graph (M12-D1)
symbols/discovered_functions.csv   functions Ghidra never defined (M12-D2)
tools/decomp_frontier.py           the frontier and its layers (M12-D3), with test_decomp_frontier.py
game/hybrid/include/game/hybrid/replacements.h   + JSRF_REPLACE_THISCALL
game/hybrid/src/rows/<area>.cpp    the per-area row tables (M12-D9)
game/hybrid/src/footprints.*       + the templates (M12-D6)
host/patch/register_keeper.*       the register-keeping entry of every row (M12-D13)
game/src/progress/                 the game-progress object 0x001EFFB0
game/src/media/                    the media loader's handlers (talk events, title, logo, mark textures) and the zone list
game/src/graffiti/                 the graffiti-spot registry at 0x002314B0, the spot task and the spot groups
game/src/text/                     the text printer, the checkpoints and the light
game/src/task/                     the root task class and the task manager at *(0x0022FCE0)
game/src/collision/, draw/, motion/, random/, digits/   the helpers S1 calls outside its window
game/src/common/                   folded functions named for their shape (M12-D8)
game/src/crt/atol.cpp              _atol (M12-D11)
tests/game/test_<area>_*.cpp       each area's unit tests
```

## 4. Inventory

The plan takes the closable list from `decomp_frontier.py --window 0x00038000-0x00040540 --layers` (Task 1). By the survey (Appendix A, S1):
- layer 1, 97 functions;
- layer 2, 37;
- layer 3, 11;
- layer 4, 7.

That makes 152 closable. Another 22 need the registry and 13 are blocked. The survey's list is an estimate; the tool's output is binding, and the plan's ledger records any difference.

## 5. Execution order

1. The call graph: the export, re-export, validation, the frontier tool and `decomp_progress`.
2. Infrastructure:
   - per-area tables;
   - the thiscall binding;
   - padding rows;
   - footprint templates;
   - `_atol`.
3. Survey S1's layouts: the progress object, the 0x002314B0 object, and the title and talk-event records. Write the area headers.
4. S1 by layer and class, in batches (M12-D10). Each batch is checked by unit tests, then every-call A/B, then the hash compare, before the next layer starts.
5. `integration_diff`, `kNotReached`, the area READMEs, `decomp_progress`, docs; the full suite on both presets and the portable check; the final review; the PR.

## 6. Risks

| # | Risk | Mitigation |
|---|---|---|
| R1 | Discovery mistakes a switch table, a tail chunk or data for a function. | The boundary rule (after `RET`, `JMP` or padding) and the evidence column. `validate_symbols.py` rejects overlaps. The plan checks a sample of 30 by hand against Ghidra. |
| R2 | Parallel batches name one field differently, or define the same struct twice. | Task 3 writes the area headers before any batch starts. A batch adds a field only through its brief, and the main session merges headers. |
| R3 | A method's footprint misses a write, so A/B applies the write twice and never compares it. | The hash compare catches a write A/B missed, and the templates cover the common shapes. A footprint is checked against the disassembly's stores in review. |
| R4 | Many S1 functions are never reached by the scripts. | Each has unit tests from hand-worked layouts, and the README lists them. The save scripts reach the progress object, the title scripts reach the loaders. |
| R5 | Dropping exception frames changes behaviour when the game throws. | A throw path calls `game::unreachable`. No script throws: a run that did would stop with exit code 6, and the lockstep runs would show it. |
