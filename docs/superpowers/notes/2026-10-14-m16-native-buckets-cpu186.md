# Native byte partition: actual JSRF CPU186

## Scope and reference

Private native THISCALL leaf at0x00012A20, traced by CPU185 parent records to0x000131A0/0x000131F0. Read-only Ghidra establishes stable descending byte buckets: object head+0x7FAC/tail-link+0x7FB0,256 heads+0x7FB4/tails+0x83B4, node key+0x14/next+0x40; shift masked to five bits. Four callers' passes use0/8/16/24. No float, allocation, kernel or GPU operation. Caller disassembly does not consume volatile EAX/ECX/EDX results. Public core/row integration is not adopted; hybrid A/B footprint and ABI coverage remain required.

## Validation

Host323 whole-memory/order comparisons against the verbatim translation pass, including empty/duplicate/4096-node lists, unaligned records and shift masking. Caller stack residue belongs to the existing native adapter and is excluded from core memory comparisons. Host synthetic32.0133% saving is not a Vita result. First device build failed due to private extracted-reference warnings; the corrected warning-free build uses the actual linked translated leaf, bypassing the patched slot for comparison.

Actual Vita startup passes all323 comparisons and the unchanged5% synthetic gate: translated1964277us versus native1811265us across600 full passes,7.790% saving. Test runs before guest allocation/threads; ephemeral test storage is released, full host floating environment and errno restored. Existing heap/pool/clock/stack/proof budgets unchanged. The qualification startup overhead is not a production optimization.

Same CPU185 VitaGL CPU-frame-sync archive and GPU184 shader payloads. All profiling uses actual JSRF. Four sequential captures are under `Desktop/jsrf-razor/JSRF-Razor-GLES2-GPU-vertices-v186-20261014`, with their own SELF/ELF and SHA256SUMS. PC-live663.0ms/537434 samples includes284 native sorter samples (0.052844%), confirming actual execution without proving total cost/saving. PC-late640.3ms/359587 samples.

PFT-live672.141ms/279 records loses most renderer graph. Shorter PFT-late requested10ms/native91.462ms retains4395 named records/714 names with one frequency warning and15 diagnostic errors. Renderer admission retained exclusive17.307ms interval plus12.618ms binding; fallback lowering7.823ms, nv1196.874ms and nv255.601ms. These retained aggregate records are not complete frame totals or per-call elapsed costs; inclusive parents overlap children. Late PC interval9.45%, binding7.56%, opaque scan6.07%, nv1194.91%, lowering3.01%, nv252.79% are aggregate process sample shares, not inclusive/wall percentages.

## Closure and limits

Actual configured320-second run logs run-for elapsed, app absent, configuration readback byte-identical. Monitor exits-1 at a Razor software breakpoint. Outer helper subsequently fails from Test-Bucket186LogPattern/Test-CPU185LogPattern name mismatch; original script/status/identity retained. Independent completion-proof.json verifies closure without restarting the game. Guest exit code unobserved; HUD restored by finally, no separate exact HUD readback. Final uncaptured frame3811..3991 windows8.60–8.88FPS/QPC drift0%; unpaired, no attributed FPS gain or pixel equivalence. Stable60 remains unmet.

GPU184 remains the separate fresh trace with required Vertex/Fragment Processing Job Active and ten native correlation lookups passing. This CPU build does not collect GPU data. GUI replay/full per-draw timing remains unverified.
