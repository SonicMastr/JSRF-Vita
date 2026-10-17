# Missing shader identity after the title scene

CPU287's last progress record is a cache miss for39dfc85ebac35d3c in
shaders-assoc-df24065, followed by compiling-source telemetry. A subsequent Razor
capture times out waiting for stop synchronization. The exact shader stage and
compiler location are not established by that log. The owned app was stopped;
the requested extended interval did not complete. Its earlier title capture is
usable. GPU271 previously stopped after a miss for9f310ef2c1c0a3f2; whether the
two keys describe the same source identity is unproven.

A read-only retained-record search finds149 distinct program identities and no
match for either missing key. Cache filenames are FNV-1a64(driver,NUL,identity).
The complete identity includes exact GLSL lengths/bytes, ordered bindings and
strictness. Known preceding shader pairs reproduce both namespaces, confirming
the search's key derivation. Renaming an existing cache file is invalid.

The existing qualified host translator, installed psp2cgc compiler, serialization
and reflection checker can prepare an exact new pair once its identity exists.
Next: retain exact driver and identity bytes on the target cache miss before
compilation; check complete writes, log lengths/key and stop the diagnostic run
with an explicit rendering error. Returning an ordinary cache miss alone would
continue into compilation and is insufficient. This is a separate diagnostic
build, preserving the current renderer and zeroCPUvertexfallback policy.

Extract the captured sources/bindings/profile, translate the pair with the pinned
VitaGL translator, compile with the captured strictness and established options,
check reflection/association/serialization, stage/readback the exact new record,
then prove a cache hit and actual JSRF progress beyond the former miss. Do not
inherit O3 qualification from different inputs, change budgets, add GXM wrappers
or substitute guessed source. No missing-shader fix is claimed yet.

Private shader-stall289-audit/REPORT.md and evidence.json retain search coverage,
hashes, positive controls and exact existing tool paths/commands. The audit used
no devkit, shared-build writes, downloads or shader compilation.

Diagnostic291 now captures the exact missing identity before compilation and
exits through an expected explicit rendering error (not a crash or completed
game interval). It proves the two namespace keys describe the same pair:
identitySHA25682e7a80e819ab5125864fdf29551cae5b4926ba154c3ff8ef2bbcd92a2218d4a,
strict vertex16613bytes, fragment738bytes, ordered inputs0through3. The vertex
shader uses the192constant array with dynamic indexing. This is source evidence,
not proof of the compiler's exact stall location. The last logged counter is
79086GPUdraws/zeroCPUvertexfallbacks. Original options/HUD and app absence are
verified; matching diagnostic SELF/ELF and exact inputs are in Desktop/jsrf-razor/v291.
The exact pair is now translated with the pinned VitaGL translator and compiled
with the installed PC compiler at O1. The strict vertex SDB verifies fastmath
false, exact source, GUIDs and attribute resources. An initial fragment compile
succeeded but its SDB showed fastmath false: the new adapter placed bestprecision
after fastmath, and that preset reset the option. The checker rejected it. The
adapter now follows the existing compiler pipeline: bestprecision before the
final explicit arithmetic option. A failing ordering test now passes, as do all
30 adapter tests. The rejected invocation remains intact; only the fragment was
compiled again into a separate directory, with fastmath true verified in its SDB.

The existing serializer derives the four attribute resource slots from reflection
and builds both exact driver-namespace records. Both pass the production decoder,
GXP header/GUID checks and serialization checks. This is host validation, not an
SDK/device rendering check. CPU39dfc85ebac35d3c record SHA256 is
efcbb728839173aa0e1eab84f1bb4e27ef1e6b66e0939043e0e1369a6fbf2b75;
GPU9f310ef2c1c0a3f2 is
e1a9ae3df1530f668a2344dccbc8e98cc17267dba7cff0313c03e21458d93e85.
Both were absent on the target, staged with only the shell active and read back
byte-identically. Exact PC SDB associations were added to the existing host0
association directory without replacing other files. Actual293 uses the unchanged
frozen288 SELF/ELF for the cache-hit/progress trial.

Actual293 proves the CPU cache hit, advances through frame2041 and completes its
requested180seconds:91719GPUdraws/zeroCPUvertexfallbacks, no new shader miss or
rendering error. Application absence and original options/HUD are independently
verified. This resolves the encountered pair's cold-compilation blockage, not
whole-game shader coverage or the GPU namespace's import. Maximum-buffer1000ms
CPU capture and matching frozen288 SELF/ELF are packaged with112verified files
under Desktop/jsrf-razor/JSRF-Razor-GLES2-gpu-only-measurement-v293-20261015.

The later scene has483443PCsamples over1039.8ms. Fourteen complete renderer
scopes average70.783ms wall/27.712ms recorded scheduled overlap; present averages
43.562ms wall/0.630ms scheduled. These waits are not hardware draw timings.
The optional opaque fixed-function vertex scan has49423samples (10.22% of
process samples) and616complete scopes totaling152.396ms scheduled overlap.
That is renderer work, not the guest game thread. store32 has23104samples,
native run_game_row16264 and indirect dispatch11764; their process-wide PC
shares do not establish exclusive per-thread/caller-subtree costs. Different
scenes and capture phases prevent treating title290 versus later293 as a gain.
Actual high/high GPU295 uses the unchanged separate frozen271 GPU image and the
exact GPU record. It completes180seconds with103024GPUdraws/zeroCPUvertexfallbacks
and the exact GPU9f cache hit. Its raw100664012-byte PMON, symbols and associations
are sealed with470verified files. Correlation and timing analysis are unverified
and deferred for the user's game-thread priority; no GPU timing gain is claimed.
