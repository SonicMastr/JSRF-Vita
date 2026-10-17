# Native byte partition: actual JSRF CPU186

## Scope and reference

Private native THISCALL leaf at0x00012A20, traced by CPU185 parent records to0x000131A0/0x000131F0. Read-only Ghidra establishes stable descending byte buckets: object head+0x7FAC/tail-link+0x7FB0,256 heads+0x7FB4/tails+0x83B4, node key+0x14/next+0x40; shift masked to five bits. Four callers' passes use0/8/16/24. No float, allocation, kernel or GPU operation. Caller disassembly does not consume volatile EAX/ECX/EDX results. Public core/row integration is not adopted; hybrid A/B footprint and ABI coverage remain required.

## Validation

Host323 whole-memory/order comparisons against the verbatim translation pass, including empty/duplicate/4096-node lists, unaligned records and shift masking. Caller stack residue belongs to the existing native adapter and is excluded from core memory comparisons. Host synthetic32.0133% saving is not a Vita result. First device build failed due to private extracted-reference warnings; the corrected warning-free build uses the actual linked translated leaf, bypassing the patched slot for comparison.

Actual Vita startup passes all323 comparisons and the unchanged5% synthetic gate: translated1964277us versus native1811265us across600 full passes,7.790% saving. Test runs before guest allocation/threads; ephemeral test storage is released, full host floating environment and errno restored. Existing heap/pool/clock/stack/proof budgets unchanged. The qualification startup overhead is not a production optimization.

Same CPU185 VitaGL CPU-frame-sync archive and GPU184 shader payloads. All profiling uses actual JSRF. Four sequential captures are under `Desktop/jsrf-razor/JSRF-Razor-GLES2-GPU-vertices-v186-20261014`, with their own SELF/ELF and SHA256SUMS. PC-live663.0ms/537434 samples includes284 native sorter samples (0.052844%), confirming actual execution without proving total cost/saving. PC-late640.3ms/359587 samples.

PFT-live672.141ms/279 records loses most renderer graph. Shorter PFT-late requested10ms/native91.462ms retains4395 named records/714 names with one frequency warning and15 diagnostic errors. Renderer admission retained exclusive17.307ms interval plus12.618ms binding; fallback lowering7.823ms, nv1196.874ms and nv255.601ms. These retained aggregate records are not complete frame totals or per-call elapsed costs; inclusive parents overlap children. Late PC interval9.45%, binding7.56%, opaque scan6.07%, nv1194.91%, lowering3.01%, nv252.79% are aggregate process sample shares, not inclusive/wall percentages.

## Adoption (fold of the private chain, 2026-10-16)

The private native leaf is replaced by portable game code, the M12 way: `task::radix_pass_descending` in `game/src/task/radix_pass.cpp`, with the row `JSRF_ROW(THISCALL, 0x00012A20, task::radix_pass_descending, "5356578BF98D", footprints::radix_pass_sorted, nullptr)` in `game/overrides/task.inc`. Both hosts take it from there: the hybrid host replaces the original, and jsrf-native overrides the translation. The bucket186 probe, its microbenchmark and its preboot comparisons are not ported; their coverage moves into `tests/game/test_task_manager.cpp`.

- Layout: `TaskManager` names `sort_first` (+0x7FAC), `sort_last_link` (+0x7FB0), `bucket_first[256]` (+0x7FB4), `bucket_last_link[256]` (+0x83B4) and `unknown_0x87B4[0x28]`, with static_asserts. `SortNode` is a separate view of a node: key +0x14, link +0x40. The nodes are tasks: 0x000110A0, 0x000112D0, 0x00011500, 0x00011730 and 0x00011960 compute +0x14 from the float at +0x10, append the task with 0x00012A00, call 0x000131A0 (passes 0, 8, 16, 24) and walk the result from 0x000129F0 through +0x40.
- Callers: 0x000131A0 reloads ECX from ESI before each call and returns after the fourth; its five callers load ECX and call 0x000129F0 next. 0x000131F0 reloads ECX from EDI before each call and, after the fourth, compares EBP and reloads EAX before using it. Neither reads EAX, ECX or EDX left by the pass.
- Unit tests: an empty list, one node, duplicate keys (stability), bytes above and below the shift, shifts 0/8/16/24, counts 32/33/0x80000000/0xFFFFFFFF (SHR masks CL to five bits), nodes at odd addresses, and four passes over 200 nodes equal to a stable descending sort.
- Footprint: the 0x808 bytes from +0x7FAC, plus each node's +0x40. Past seven nodes, the links are cut into runs at the widest gaps (`each_or_clusters`), never one span. In `new_game.txt`, one list held nodes at 0x05Dxxxxx and 0x07E4xxxx. A single span across them crossed decommitted arena pages, and the A/B snapshot faulted reading 0x0675F000.
- In the game: every-call A/B (`--ab task::radix_pass_descending --ab-every 1 --deterministic`, 120 virtual seconds) ran to `--run-for` with 88,750 comparisons over `new_game.txt`, 85,164 over `save_game.txt` and 144,334 over `load_game.txt`.
- Hash compares: `integration_diff` (every row, both runs `--stack-scrub`, and its every-64th-call A/B, which reaches the row) and `integration_native` (jsrf-native with every override against the hybrid host's `--recompiled all` run) pass with the row, as does `scripts/portable_check.sh` (GCC, Clang, ARMv7; AArch64 was not installed).

## Closure and limits

Actual configured320-second run logs run-for elapsed, app absent, configuration readback byte-identical. Monitor exits-1 at a Razor software breakpoint. Outer helper subsequently fails from Test-Bucket186LogPattern/Test-CPU185LogPattern name mismatch; original script/status/identity retained. Independent completion-proof.json verifies closure without restarting the game. Guest exit code unobserved; HUD restored by finally, no separate exact HUD readback. Final uncaptured frame3811..3991 windows8.60–8.88FPS/QPC drift0%; unpaired, no attributed FPS gain or pixel equivalence. Stable60 remains unmet.

GPU184 remains the separate fresh trace with required Vertex/Fragment Processing Job Active and ten native correlation lookups passing. This CPU build does not collect GPU data. GUI replay/full per-draw timing remains unverified.
