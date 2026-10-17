# M16: CPU182, copy attribution and bounded follow-ups

CPU182 profiles actual JSRF using exactly GPU180's shader payloads, reframed
for the CPU-tracer VitaGL archive. Runtime compilation remains O1; 19 NV vertex
pairs use imported offline O3 binaries, two retain explicit O1 fallbacks and
12 non-NV pairs remain unchanged O1. Numeric options, memory budgets and clocks
are unchanged. No public renderer optimization is adopted from this trial.

## Capture and completion

The frame2401 trigger reports 5.66 FPS. Razor records 628.7 ms, 451,322 PC
samples and 1,391 named functions. Binding checks account for 9.47% of samples,
interval proofs 9.23%, store32 5.16%, and the module-only SceLibKernel range
14.54%. These are aggregate PC shares, not inclusive function durations.
The observed application occupancy on cores0/1/2 is 70.89/67.25/79.57%;
scheduler residence does not establish explicit affinity masks. Detailed
scope markers are disabled. GPU180 is a separate interval, not a paired trace.

The original runner returns failure because its literal breakpoint-marker
check misses a mixed-encoding console log. The unchanged raw log contains the
software-breakpoint marker after literal NUL removal. A separate
completion-proof.json records that evidence without rewriting the original
completion.json: run-for elapsed, the app is absent, and prior configuration
readback matches. The guest exit code remains unobserved.

The Desktop/jsrf-razor/JSRF-Razor-GLES2-GPU-vertices-v182-20261014 package
retains cpu.rzr, SQLite, reports, own SELF/ELF, build/source identity, raw logs,
completion proof and hashes. SELF SHA256 is
7c086cd0c45fc8885335405d8ef3e1e4cf78545c1ec00b9b724b064e05eadac5;
ELF SHA256 is
b585779c710e312de776c6c8ad932c8042ee637892c46b4797459bcab2b1fa30.
GPU180's native-correlated PMON and sampled timeline remain available.

## Copy/fill attribution limits

CPU182's kernel executable has fingerprint23731055 and size59608, matching
retained CPU102 metadata. Historical exports and exact unwind interval starts
qualify the relative ranges: memcpy 53,995 hits (11.96374% of all PCs), memset
8,825 (1.95537%), and 164 kernel hits remain unnamed. Current CPU182 exports
and raw bytes are absent. Matching fingerprint/size is not a cryptographic
byte-identity proof; do not present these historical names as native CPU182
symbols. Samples do not identify callers, copied bytes, memory types or time.

The older [caller census](2026-10-13-m16-copy-caller-census.md) already measures
upload and frame-append traffic. Its uncached-main mapping must not be called
CDRAM. One-frame upload views already exist in the private renderer; repeating
that implementation or replacing memcpy with a slower generic loop is not a
new optimization. Those older caller counts are not CPU182 caller counts.

## Follow-ups and rejected route

The identical-two-texture material-bank route removes only three of575 draws
in each retained143 frame2401–2403: 0.521739% potential submission reduction.
It is stopped without deployment. Conditional bank sampling lacks a qualified
GPU helper/derivative and native-fetch proof; a constant triangle selector
alone does not establish that contract.

The immutable VertexDrawData cache is closed and rejected after one round.
Behavior tests pass, but the complete retained29 sequence fails the unchanged
5% gate. The final already-running benchmark reports0.970657% slower; late-key
mismatches are21.4075% slower and relative192 late mismatches56.3377% slower.
Synthetic repeated requests improve, without an observed production hit rate.
ARM validation is compile-only; no device or public integration follows.

The uniform-bank binary import is unsafe: VitaGL's serializer drops block
reflection metadata needed by linking. A separate public Cg source consumer
passes mock RED/GREEN, sanitizers and strict ARM compilation. It queries the
opaque block handle by reflected name, validates all3072 bytes and copies via
public BufferData(STREAM_DRAW). Installed host compiler13276 reflects nv_bank;
runtime compiler13225, actual linking, memory fit and GPU consumption remain
unqualified. No application GXM intervention, driver rebuild or fabricated
block index is proposed. This consumer is not yet integrated into JSRF.

The next actual trial targets [offline fragment compilation](2026-10-14-m16-offline-fragments.md).
Preparation and offline compiler success are not actual JSRF gains or production
qualification. Stable60 FPS remains unmet.
