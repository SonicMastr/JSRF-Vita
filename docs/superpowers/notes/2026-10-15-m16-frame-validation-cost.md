# Frame validation: CPU283 source investigation

The repeated index scan accounts for 19,182 of 22,080 samples inside
`rhi::validate`: 86.875% of that function and 2.9001% of the process capture.
This identifies expensive machine code, not statement durations or an FPS gain.

## Exact identity

The SELF/ELF and database hashes match CPU283 metadata. Razor records the
function at0x816B93E0, size6,128bytes. All87 sampled PCs were mapped through
verified function offsets. A diagnostic -g1 compile is byte-identical after
debug stripping. Applying all173 function relocations reproduces the frozen
ELF's complete function bytes, proving attribution to the captured function.

| validate.cpp source association | Samples |
|---|---:|
| Line58: index bounds comparison | 11,806 |
| Line57: index load | 4,491 |
| Line55: loop control | 2,885 |

Optimized mappings and sampling skid limit expression-level conclusions. The
largest PC is a scalar halfword load despite its comparison-line association.
The memcpy index load is inline machine code, not a global memcpy call.

## Existing generated code and next experiment

The ARM code already checks eight indices with NEON when count is at least8
and the pointer is16-byte aligned. The scalar loop has14,577samples (66.019%
of validate); the vector loop has4,585 (20.765%). These counts do not measure
alignment or draw-length frequencies: paths have different costs and lengths.
FrameList aligns arena ranges to4bytes; first-index offsets also affect alignment.

A useful next experiment handles alignment efficiently while retaining unaligned
reads, used-range bounds, empty draws, invalid-index rejection and existing error
precedence. Adding NEON without inspecting the existing code would duplicate
work. The actual JSRF trial must decide its value; no implementation is claimed.

## Separate resource-table work

apply_texture_commands copies its live map and destroyed-id set every frame,
even without create/destroy commands. A const path could avoid those copies
while retaining command-order/lifetime checks. This cost is outside the named
validate samples; actual table sizes and exclusive time remain unmeasured.

Numeric vertex admission stays removed. Structural/index checks do not authorize
CPU vertex fallback or GXM changes. Private frame-validation284-audit/REPORT.md
records exact source references and required tests. Its source-profile directory
retains full mappings, disassembly, identity proofs and reproducible scripts.
Analysis did not mutate the shared build or device. CPU283 with matching SELF/ELF
remains available under Desktop/jsrf-razor.

## Candidate288: bounded unaligned scan

The index-validation spec/plan adds a byte-addressed helper with explicit NEON
maximum reduction on little-endian ARM. It loads only complete eight-index
groups, checks the reduced maximum once, and checks a scalar tail. The existing
layout/arena/subrange checks and error precedence remain in check_draw. A vertex
range above65535 needs no scan because every uint16 index is in range.

Focused Windows tests pass12cases/143664assertions; the standalone GCC ASan/UBSan
run passes2cases/143620assertions at every byte alignment and allocation tail.
Actual Vita object disassembly shows vld1.8 without an alignment qualifier,
vmax.u16 and vpmax.u16, with no16-byte alignment gate on the vector loop.
The actual JSRF288 build is warning-free. It adds a pre-game ARM comparison probe
outside the capture interval. This trial uses the generic bridge and collision283
control, not specialized-entry286.

Actual JSRF288 completed its135second requested interval with78878GPUdraws and
zeroCPUvertexfallbacks. The ARM probe passed143620comparisons. The maximum-buffer
CPU capture contains620745samples over1106.8ms, with163872module-only,
68614unresolved and10932ambiguous samples. Validation averages6.380ms across6
complete scopes versus9.941ms across7 in283. Renderer means67.511versus71.441ms;
sampled frame bars174.485versus171.206ms show no net FPS improvement. This is an
initial CPU-scope reduction, not a paired whole-frame saving. The candidate
window has3911draw submissions versus4064in283, with differing frame counts.
Validation PC share is1.938% versus3.338%; process sample shares are not durations.
App absence and restored options/HUD are verified; probe1329 is visually coherent.
Matching SELF/ELF, report, comparison and hashes are in Desktop/jsrf-razor/v288.
Repeat290 uses the same frozen288image and completes135seconds with77814GPUdraws
and zeroCPUvertexfallbacks. Its7validation scopes average6.464ms and7renderer
scopes67.854ms;6frame bars average168.966ms. The two candidate captures repeat
the validation reduction (approximately35–36% versus control283), while whole
frame measurements vary across the control. No qualified FPS/adoption claim.
Candidate executable text increases1858bytes including the pre-game probe;
.bss and initializer placement are unchanged. Renderer/context/collision/driver
bytes match control283 exactly. Repeat290 retains its own capture and symbols.

CPU287 independently packages the specialized-entry286 experiment's usable
title capture with matching SELF/ELF. Its later run stopped in a shader cache
miss/compilation and its second capture failed stop synchronization. App absence
and restored configuration are verified. It did not complete the requested
interval; no final-run counters or FPS improvement are claimed.
