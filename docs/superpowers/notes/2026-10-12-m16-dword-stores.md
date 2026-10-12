# Cortex-A9 dword-store call overhead

Actual JSRF v31's garage PC trace resolves `store32` at6.10% and `note_write`
at4.78% of49,097 process samples over541.055ms. These are sample shares,
not exclusive elapsed time or a whole-frame saving. Frozen ELF disassembly
confirms a separate hook call inside the dword-store helper on the private
generated-code `-Os` profile. Runtime symbol addresses include a relocation
bias; inspect the matching ELF rather than treating runtime PCs as ELF PCs.

The first tiny translation unit already inlined the hook and generated
identical baseline/candidate code. It cannot represent the observed JSRF
call shape. The subsequent baseline explicitly retains the split hook call
observed in JSRF. Both implementations still use the same guest base,
unaligned memcpy and optional hook before the write. The frozen objects and
linked disassembly make that modeling limitation reviewable.

Actual-device trials compare64 hooked and64 unhooked dword writes, including
unaligned offsets, signed-zero/NaN bit patterns and unchanged adjacent bytes.
Six rounds alternate implementation order,4,194,304 stores per implementation
per round. ARM remains333MHz; the probe requests application core1. The
successful runs exit0 and TMServer verifies no remaining application.

| Candidate | Baseline total | Candidate total | Local result |
|---|---:|---:|---|
| Inline only `note_write` |1,388,621us |1,909,268us |37.49% slower; rejected |
| Inline hook and `store32` |1,386,915us |1,172,625us |15.45% lower; passes5% local gate |

Actual JSRF v32 completes the full2998 route with GPU86,227/CPU9,575,
unchanged guest peaks, exact configuration restoration and no remaining app.
Its matching-symbol PC trace exports without native errors:69,968 samples
over884.071ms. The separate `store32`/`note_write` sample names disappear,
but work inside inlined callers remains; their disappearance is not a saving
measurement. The longer window cannot be compared as equal elapsed work.

Both v31 and v32 garage observations at frames2821/2881/2941 are
1.72/1.73/1.73fps. No meaningful actual-game FPS improvement is established.
Text grows10,789,110→13,095,472bytes, or21.38%; data/BSS are unchanged.
Reject this integration and restore the original compiler policy. Preserve
the private candidate, source patch, matching SELF/ELF and CPU trace under
`Desktop/jsrf-razor/JSRF-Razor-GLES2-GPU-vertices-v32-20261012`.
Exact host regression checks pass39 recompiler cases/1,258 assertions;
the hook-order/unaligned regression remains useful without this compiler hint.
Production59.94Hz, memory, pixels, hashes and audio remain open.

Private files and binaries are in `Desktop/jsrf-razor/JSRF-Razor-write-inline-v5-20261012`.
Rejected v4 retains its own sources/binaries/results. The earlier v2 standalone
probe failed before `main`: missing ELF relocation metadata caused a startup
kernel invalid-memory-access error. v3 fixes relocation retention but rejects
an incorrect affinity-mask request before timing. Neither supplies performance
evidence; their failure logs remain retained. No production clock, watchdog,
numeric or performance threshold was changed.

The [Monster Hunter optimization guide](https://github.com/Grarak/mh3-wii/tree/main/docs/optimizations)
motivates inspecting emitted ARM call/memory overhead alongside native shader,
material and threading costs. Its reported gains belong to that game; they do
not establish JSRF gains. v31 still observes garage1.72–1.73fps and roughly
540ms render execution. This loop improvement cannot establish that rendering
fits a16.7ms frame or replace further rendering optimization.
