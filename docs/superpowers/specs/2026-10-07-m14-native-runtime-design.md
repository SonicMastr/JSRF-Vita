# M14: The native runtime — Design

- **Date:** 2026-10-07
- **Status:** Accepted for implementation (the route of spec M13 §3, under the user's direction of 2026-10-07: "go all in on a vita port right now").
- **Parent specs:** M13 (`2026-10-07-m13-vita-port-design.md`, §3 sketches M14), M4b (deterministic mode, the arena, the run token, the stack split), M11 (kernel services), M9 (`xmem`, guest memory).
- **Inventory:** `docs/superpowers/notes/2026-10-07-m14-pointer-inventory.md` lists every pointer field, out-parameter, dereference and guest call in the four libraries this spec changes.

## 1. Goal

The recompiled game runs without the XBE's x86 code. A native host, `jsrf-native`, maps the XBE's sections into one block of guest memory, starts the translation of the entry point, and runs the game on the same kernel and XDK libraries the hybrid host uses. It builds for x64 Windows (the full renderer) and x64 Linux (null renderer and audio), and it is what M15 builds for the Vita. The Vita's ARMv7 is 32-bit like the Xbox, but its guest memory cannot sit at the Xbox's addresses, so the work is the same as for x64.

M14 lands as two pull requests:
- **M14a, the libraries at a base:** `xkrnl`, `xd3d8`, `xdsound` and `xapi` work with guest addresses through `xmem`, with the low arena (D1-D5). This is checked on the hybrid host and in unit tests on x86 and x64.
- **M14b, the native host:** the adapters, the native thread model, `jsrf-native`, the cross-host hash comparison and the overrides by address (D6-D11).

### 1.1 Exit criteria

M14a:
1. **The libraries reach guest memory only through `xmem`.** Every pointer the guest sees is a guest address. Their unit tests run at a non-zero `xmem` base on x86 and x64, with the Xbox layouts' `static_assert`s holding on both.
2. **The hybrid host is unchanged in behaviour.** It runs with the low arena (D1), and the full suite passes on both presets, the real-game integration tests included. A run is not compared with one from before the change, since hash logs are per build.

M14b:
3. **`jsrf-native` runs to the title** on x64 Windows (MSVC, SDL GPU renderer) and x64 Linux (GCC in WSL, null renderer and audio), in deterministic mode.
4. **It matches the hybrid host.** Deterministic runs of `new_game.txt` on `jsrf-native` (x64 Windows) and on the hybrid host with `--recompiled all` write identical hash logs for 60 virtual seconds. Both runs use the same replacements.
5. **Tests and portability.** The adapters, the guest layout and the native thread model have unit tests. `portable_check.sh` builds `jsrf-native`'s core with GCC, Clang and ARMv7.
6. **Docs.** AGENTS, README and this spec describe the native host.

## 2. Decisions

| # | Decision | Rationale |
|---|---|---|
| M14-D1 | **One guest layout on every host.**<br>- Guest memory is one block from guest address 0. The XBE image sits at its own addresses (0x00010000-0x00288620). The arena sits at **0x02000000 and holds 128 MB**: the 32 MB low pool, plus 96 MB for virtual and Mm memory and stack blocks. The block ends at 0x0A000000.<br>- The arena moves there on the hybrid host too, from 0x10000000 (512 MB).<br>- The game's measured peak is 64 MB reserved and 56 MB committed, plus the pool (M4b survey §8.1; M13's 120 s runs log the same 16 MB steps).<br>- `jsrf.exe`'s image must end below 0x02000000. It is 19.5 MB today, ending near 0x0137_0000, and `check_layout` refuses to boot if it grows past the limit.<br>- On a 64-bit host the block is reserved whole and committed as the kernel commits. On the Vita (M15) it is one memory block; M15 decides whether the 29.5 MB hole between the image and the arena is backed.<br>- `xmem`'s base is the block's address; the hybrid host's is 0. | A guest address is one addition away from a host pointer everywhere, the cheapest access for translated code on the Cortex-A9. Every host lays guest memory out alike, so hash logs compare across hosts. The Vita cannot reserve address space without memory behind it, so the block must be small. |
| M14-D2 | **The guest sees only guest addresses.**<br>- Every pointer field of the Xbox structures the libraries share with the game becomes `xmem::GuestPtr<T>` or `xmem::GuestAddr`, 32 bits on every host: `xbox_types.h`, `kpcr.h`, `DSBUFFERDESC`, and the shadows' and records' address slots. Their `static_assert`s then hold everywhere.<br>- `HANDLE`, `PVOID`, `SIZE_T` and `ULONG_PTR` values the guest sees are 32-bit.<br>- Host-only state keeps host pointers: the arena's maps (keyed by guest address), the handle table, the thread lookup (keyed by the KTHREAD's guest address), the timer queue, the texture cache and the mixer's voices. | The libraries already describe the Xbox layout. Only the pointer fields are host-sized, which is wrong on any host but 32-bit x86, and a host pointer stored in guest memory is wrong wherever the base is not 0, the Vita included. |
| M14-D3 | **Exports take guest addresses.**<br>- A kernel export or XDK replacement takes each pointer parameter as `xmem::GuestPtr<T>`. A parameter passed in a register (fastcall's ECX/EDX, thiscall's `this`) is `xmem::GuestAddr` instead, because MSVC passes a class in a register's place on the stack.<br>- It returns a pointer as `GuestAddr`, and converts with `xmem::host` inside.<br>- On the hybrid host (base 0) a `GuestPtr<T>` is the 4-byte value the guest pushed, so the thunks and patches call the same functions unchanged.<br>- Host code that calls an export (the libraries' own calls, the tests) passes guest addresses of guest memory. | The ABI of every export becomes "N dwords in, a dword (or EDX:EAX, or ST0) out" on every host. So one adapter template serves them all (D7), and nothing converts per argument kind. |
| M14-D4 | **Guest-visible allocations have host-independent sizes.**<br>- A host object whose address the guest holds is split into two parts: a fixed-size record in guest memory, the same size on every host, and the host state in a host table keyed by the record's guest address. This covers a thread's context (its KTHREAD and KPCR records stay in the pool), a file or link object, a shader record, a DirectSound object or buffer, and an XInput handle.<br>- Pool and arena allocations happen in the same order with the same sizes on every host. | The game keeps pool addresses in hashed memory (texture headers in its heap objects, thread pointers, input handles). A pool laid out by `sizeof` of host objects would differ on x64 and break D8's comparison. |
| M14-D5 | **The libraries' own kernel objects live in guest memory.**<br>- The vblank source's and the mix clock's KTIMER and KDPC are allocated from the pool, so the timer queue and its LIST_ENTRY links hold only guest addresses.<br>- A DPC routine that is host code is a registered host routine. Its KDPC's DeferredRoutine holds a host-routine id (0xFFFF0000 + n, never a guest code address), and the DPC dispatcher calls it directly.<br>- The vblank callback's D3DVBLANKDATA is a pool record. | The guest-visible kernel structures then hold 32-bit guest values on every host, and the virtual clock's timer order does not depend on where an object lives. |
| M14-D6 | **Guest code the libraries call.**<br>- `xkrnl::call_guest(GuestAddr fn, args, count)` becomes a hook. The hybrid host installs today's stack switch. The native host pushes the arguments and a sentinel return address on the thread's guest stack and calls `game::recomp::call_indirect` with the thread's `Cpu`.<br>- This covers the entry point, thread start routines, DPCs, APCs, the I/O completion routine, the vblank callback and SetLastError.<br>- SEH dispatch (`RtlRaiseException`, `RtlUnwind`) stays hybrid-only. The native host stops with a message if the game raises (M13-D12). | The kernel already funnels every host-to-guest call through one function. |
| M14-D7 | **Adapters at the edges.**<br>- A kernel export or XDK replacement is reached from translated code by address (`game::recomp::call_external`).<br>- Each registration row (`implementations.cpp`, the replacement tables) instantiates `game::native::adapter<&Function, Convention>`, a template. It reads the function's parameters as dwords from `Cpu` and the guest stack (two for a 64-bit value), calls the function, writes EAX, EDX:EAX or ST0 by its return type, and pops the stack by the convention.<br>- A table test instantiates every row and checks it against the convention the registry already checks. | The adapters come from the C++ signature. Nothing is generated or written twice, so a function cannot drift from its adapter. |
| M14-D8 | **Threads.**<br>- Each guest thread is a host thread (`xplat_thread_create`) with its own `Cpu`. Its guest stack is an arena stack block in every mode, as deterministic mode's are today (M4b-D13). The host thread's own stack holds the translation's C++ frames: 1 MB on desktops, an M15 setting on the Vita.<br>- The run token, the virtual clock and deterministic mode carry over unchanged, and normal (paced) mode runs too.<br>- `fs:` comes from two pool records. Each thread's KPCR is the fake KPCR the kernel builds today (`Cpu::fs_base`). Its TIB (`Cpu::tib_base`) is an NT_TIB whose ExceptionList starts at 0xFFFFFFFF. | This is the scheduling model the hybrid host verifies, without x86 stacks. |
| M14-D9 | **`jsrf-native`** (`host_native/`).<br>- It loads the XBE with the same parser, mapping the sections into the block. It creates the kernel with the block's arena, registers the translation and the adapters, and runs the entry point's translation on the main guest thread.<br>- The render loop, input, audio, lockstep hashing and the CLI core move from `host/` into a library both hosts link (`host_common/`).<br>- Its command line is the hybrid host's, minus the patching, A/B and stack-scrub options. | The hybrid host's boot already separates loading, the kernel, the renderer and the run; only the patching is x86. |
| M14-D10 | **Verification across hosts.**<br>- The hybrid host's `--recompiled all` run and `jsrf-native`'s run of the same script, both deterministic with the same replacements, write identical hash logs (the same layout, D1, D4).<br>- The hash log header's host fields name the build. A cross-host compare checks the XBE, the zcache and the script, not the host build.<br>- A divergence is found with `--dump-frame` on both hosts and `tools/lockstep_diff.py`. | The hybrid host matches the original (M13), so matching it closes the chain. |
| M14-D11 | **Overrides by address** (M13-D9, moved here).<br>- Each area's rows become an X-macro list (`game/overrides/<area>.inc`) holding the address, function, convention, bytes, footprint and lockstep reason.<br>- The hybrid build expands each list into today's row tables. The native build expands it into adapters (D7) that the dispatch table lists in place of the translation. | One list serves both builds. A decompiled function, or one of M16's hand-optimized hot paths, replaces its translation everywhere as soon as its row exists. |

## 3. Order

M14a:
1. The low arena (D1) on the hybrid host, with the layout check.
2. `xkrnl` at a base: the types (D2), the export signatures (D3), the arena handing out guest addresses, the split objects (D4), the pool-allocated timers and host routine ids (D5), `call_guest` as a hook (D6), and the unit tests at a non-zero base through one guest-memory test fixture.
3. `xd3d8`, `xdsound` and `xapi` at a base, in parallel batches (spec M12-D10), on the kernel of step 2.
4. The full suite on both presets, the portable check, the review, then the PR.

M14b:
5. The adapter template and the tables (D7); the native `call_guest` (D6); the thread model (D8).
6. `host_common/` split out of `host/`; `jsrf-native` on x64 Windows (D9), then Linux with the null backends.
7. The cross-host hash comparison (D10).
8. Overrides by address (D11).
9. Docs, the review, then the PR.

## 4. Risks

| # | Risk | Mitigation |
|---|---|---|
| R1 | Something already sits at 0x02000000-0x0A000000 when the hybrid host's `main()` starts (the loader's heap or stack). | Step 1 probes the address map at `main()` on both presets. The arena reservation fails loudly, as today. |
| R2 | A host pointer still reaches guest memory somewhere in the libraries. | Their unit tests run at a non-zero base. On x64, `xmem::guest` aborts on a pointer outside the block. The D10 hash compare catches whatever remains. |
| R3 | The 128 MB arena is too small later in the game. | The arena logs its peak in 16 MB steps. The M13 scripts' 120 s runs stay under 96 MB with the pool. A later milestone can grow the block within the Vita's budget. |
| R4 | The translation's C++ frames overflow a host thread's stack in deep guest recursion. | 1 MB stacks on desktops. The Vita's stack size is an M15 setting, measured. |
| R5 | Changing every export signature breaks the hybrid ABI somewhere (a class passed where MSVC expects a register). | D3's register rule, the registry's convention check, and the full real-game suite on both presets before M14a's PR. |
