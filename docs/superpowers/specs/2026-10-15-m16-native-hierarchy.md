# M16: native game-thread hierarchy traversal

Actual297 establishes positive inclusive game-thread cost for0x0005F0F0, the
animation setup around recursive0x0005E9B0. Private298/299 refine its traversal
and callback boundaries. The first implementation replaces the traversal's
translated control flow with a readable Cpu& native routine. It retains the
installed matrix, interpolation and angle helper slots and dynamic callbacks.
It does not claim to remove the entire measured parent cost.

Authority: the308-byte original0x0005E9B0 disassembly retained by investigation204,
the unchanged generated recomp_04.cpp and the M13/M14 Cpu/guest-stack contract.
Preserve the three-argument cdecl entry, null-path save differences, every guest
stack write and return address, helper entry state, callback order, recursive
child-before-pop-before-sibling order, and the16-byte mutable cursor advance.
Reload cursor/node/owner fields at their original points across helpers and
callbacks. In particular the indirect call pushes its return before reading
the target table, matching the generated native macro even when they alias.
No immutable-pose cache, skipped callback, typed-helper shortcut or GPU change
belongs to this experiment. Keep zero CPU vertex fallback unchanged.

Test against the exact private generated body with controllable helper and
callback mutations. Compare complete Cpu bytes, full guest memory including
stack residue, ordered writes and complete helper-entry state. Cover flag
combinations, signed endpoint order, null/recursive/sibling paths and mutable
aliases. Deliberately broken variants must fail relevant tests. Compile the
candidate with actual Vita flags and inspect its emitted size/calls.

Integrate privately through an affected-shard overlay; freeze exact candidate,
source identities, SELF and ELF. Keep aligned state-preserving diagnostic scopes
equivalent to299 so nested cost remains interpretable. Run actual JSRF with the
same route and prepared shaders, maximum-buffer CPU capture and normal closure.
Report CPU evidence, correctness limits and any regressions. A smaller ARM body
or passing harness is not a measured game-thread speedup. CPU improvements need
not meet a5% displayed-FPS gate, but require comparable actual evidence before
adoption. Preserve all unrelated changes and profiling workflows.

Actual300's control-flow-only candidate is unadopted: animation-root mean CPU
is4.287% higher than299 in independent diagnostic windows. Private301 replaces
only the eight already-native matrix/lerp call sites with compile-time typed
keeper/switch adapters, reusing286's exact residue semantics. It preserves
argument copies, callback floor and all required guest-stack writes; it does
not reassociate arithmetic. Keep0x0005D3B0 and handlers on their installed paths.
The private native body requires unchanged helper mappings and ownership of
recursive0x0005E9B0, with no Cpu-observing write hook throughout the walk.

The301 handoff passes2,170 walker and12,288 real-helper comparisons under GCC,
Clang and sanitizers, with four deliberate regressions rejected. ARM compile
has no generic game-row bridge reference for these helpers. Those are host
semantic and compile-only results, not actual Vita execution or performance.
Integrate privately with299/300-equivalent aligned scopes and test actual JSRF
before adoption. Broader object-callback attribution302 is a separate diagnostic
on299, not evidence for the native301 candidate.

## Next measured material traversal306

Actual304 prioritizes whole0x0006B6A0 (590original bytes), whose14complete
game-thread calls occupy119.662ms scheduled union. Only1.947ms is inside the
observed animation root; the rest includes unscoped downstream callbacks and
must not be called removable own-function cost. The smaller recursive7EA80
prototype305 is retained but deferred:11.150ms union/720calls inside81860's
300.587ms. Do not spend the next device trial on that smaller target.

Authority: read-only Ghidra0x0006B6A0, original XBE bytes and unchanged generated
recomp_04.cpp. Preserve five selected model callbacks, the visibility bitset at
20C6C8,80-byte records,20-byte material entries, renderer-state transitions,
all guest-stack residue and dynamic callback target/argument ordering. Reload
counts, pointers and state at original points across callbacks. No persistent
cache, removed query/set, precomputed draw table or batching assumption follows
from these measurements. Cpu-observing hooks and replacement of owned mappings
remain outside the private native contract.

The private candidate may fuse only the four verified native matrix mappings:
push1BA9C0, store1BA950, load1BA8F0 and pop1BAA50. Qualify load's real helper
and keeper/switch behavior explicitly;301 did not qualify that mapping. Compare
full Cpu, all guest memory/ordered writes and complete callback-entry state
against the exact generated oracle, including mutating callbacks and aliasing.
GCC/Clang/sanitizer passes and meaningful rejected mutants precede an actual
JSRF trial with matched scope coverage. No local correctness test establishes
CPU savings; actual game-thread measurements govern adoption.

## Ruling after actual308

Defer306 device integration: observed callbacks occupy116.178ms of6B6A0's
119.527ms, leaving3.349ms outside them.47690 alone occupies116.008ms and is a
46-byte dispatch wrapper around matrix push/pop and the selected1F97B4 table
method. Next profiling follows that indirect call with the same bounded,
aligned callback registry. Reuse the other five308 shards for faster iteration;
prove the single changed shard inverses exactly to308 after removing diagnostics.
Do not treat these inclusive costs as removable wrapper work.

Promote the qualified301 logic into host_native/runtime/model_walker.h and the
typed keeper/switch into typed_game_row.h as readable source. Re-run real-helper
oracle tests against those exact public headers and compile them for ARM before
wiring. Enable the walker only with all eight verified native mappings selected,
known recursive slot ownership and no Cpu-observing hook. Preserve partial/none
replacement selection, dynamic5D3B0 and handler dispatch, original bytes/RET
validation and override reset tracking. Header publication is not adoption.

## Private per-record traversal318

Actual313 places147.305ms scheduled CPU in238complete5C840 calls, with112.569ms
inside observed child union and34.736ms outside it.159650's92.119ms is inclusive
downstream draw work, not promised removable wrapper cost. Qualify a private
whole5C840 native Cpu routine as a bounded candidate while investigating that
draw interface. Do not spend a device run before full-state qualification.

Authority:323original bytes/105instructions, discovered_functions.csv and the
unchanged generated oracle retained in material-record312-audit-v1. Preserve
the cdecl entry, conditional save/restore paths, two point/bounds tests,32-byte
record traversal, post-callback mutable count/pointer reloads, guest statistics,
three resource queries on a change, every dynamic vtable load and original
return-push-before-target-read order. The successful path tail-calls matrix pop
with the caller's existing return slot; the rejected path returns directly.

Fuse only the selected native matrix push/translate/point-transform/pop rows
with exact typed keeper/switch residue. Point-transform1BAB20 must receive new
independent real-helper qualification;301/306 do not qualify it. Dynamic clip,
texture/state and draw calls remain dynamic. No cached visibility, removed
resource query, immutable object table, draw batching, renderer/GPU change or
CPU fallback is inferred. Require no Cpu-observing hook and fixed owned mappings.

Compare complete Cpu, full guest memory/stack residue and ordered callback-entry
state against the exact generated body under GCC/Clang/sanitizers. Challenge
aliasing, callback count/state/pointer mutations, clipping outcomes, signed/unsigned
edges, tail cleanup and meaningful deliberately broken variants. ARM compilation
is a compile-only result. Actual equivalent-coverage JSRF measurements decide
whether this private candidate is worthwhile.

## Private game-thread draw attribution319

Read-only interface audit316 follows159650's virtual calls through stream binding,
index binding and DrawIndexedVertices. Those XDK endpoints already have native
replacements; the wrapper's inclusive CPU is not all removable translation work.
Actual313 has no complete native child scope coverage within159650, leaving the
native recorder's contribution unknown. Instrument a private copy of draw_recorder.cpp
with aligned numeric-state-preserving scopes around entry, setup, index range,
pixel snapshot, vertex branch, index copy, texture binding and frame enqueue.
Removing those scopes and their include must recover the public source exactly.
The native walker and renderer stay identical to317;318 remains independent.

This is game-thread CPU attribution only. Retain original validation, copies,
resource lifetimes and zero automatic CPU vertex fallback. Require a warning-free
Vita build, actual ELF label alignment, matching frozen SELF/ELF, the existing
prepared-shader/route gate, complete same-thread containment and scheduler
intersection. Marker overhead applies; this run cannot establish a speedup.

Actual319 establishes native recorder work inside159650:672complete calls,
120.092of136.174ms inclusive scheduled CPU. Its fixed-function vertex branch
occupies50.187ms there, including source copying and CPU state preparation;
it already transforms vertices on the GPU. Follow-up320 adds only three private
scopes for vertex copy, fixed-function state preparation and indexed compaction.
Prove removal recovers319 exactly and retain319's labels. This distinguishes
repeated arithmetic from memory traffic before choosing the next optimization;
no cached resource lifetime or arithmetic shortcut is presumed safe.

## Bounded dense-compaction policy323

Actual320 splits the fixed branch under159650 into47.535ms vertex copying and
4.203ms state preparation across672calls. Defer matrix caching. Across110A0,
indexed compaction occupies41.058ms/1330calls, of which only2.032ms is under
that FVF interface; existing compaction applies only to owned NV2A input.

Qualify a private early bypass when index occurrence count is at least the
vertex span. Keep output clearing/invalid-input behavior and the existing sparse
algorithm. A bypass retains the original raw GPU inputs/indices; no shader CPU
execution or fallback is introduced. This is a cost heuristic, not proof that
every bypassed draw is dense: duplicate-heavy sparse inputs may copy more bytes.
Compare baseline/candidate fetched vertex bytes at every index occurrence,
including differing valid representations, rather than requiring identical
compaction decisions. Actual equivalent-marker JSRF CPU and copy costs decide
adoption; host tests and the threshold alone establish no performance gain.

## Public per-record promotion326

Actual322 and its independent same-image repeat complete180seconds with zero
CPUvertexfallbacks. Eleven equal helper/callback-count classes cover252control
calls,254first-trial calls and252repeat calls. Control-weighted per-call CPU
falls2.046% and2.580%; outside observed children falls6.539% and6.098%.
These local instrumented comparisons establish neither FPS nor statistical
significance, but support retaining the qualified native traversal candidate.

Promote the exact318 body to host_native/runtime/material_record.h, changing
only namespace/function name and include syntax. Requalify that public header
and public typed_game_row helper bridge against318's unchanged generated oracle
and real-helper fixtures. Keep complete Cpu/memory/ordering/numeric checks and
ARM compile-only evidence separate from actual integration. A public installer
must preserve requested partial/none selection, four actual helper identities,
original raw cdecl ownership/bytes, reset tracking and no-observer contract.
Retain the current476C0 slot function dynamically after each guest return push.

## Zero-base index recording333

Game-thread draw recording owns a synchronous copy of every source index.
When the minimum index is zero, rebasing changes no U16 value. Use the existing
FrameList::append on the original source_count; primitive consumption may trim
DrawCall::count without trimming the owned source payload. This avoids the
temporary rebase buffer and allocate's payload initialization before overwrite.
Nonzero bases and converted inputs keep their existing code. No source pointer
is retained, no GPU API changes, and no automatic CPU vertex fallback is added.

Qualification compares actual FrameList bytes, alignment, ownership, growth,
chunk boundaries, the U16 domain and converted paths against the old recorder.
Adoption requires actual JSRF game-thread index-copy and whole-recording CPU
measurements with equivalent scopes, followed by the same-binary repeat.
Independent branch/index-shape windows do not prove identical input sizes,
statistical significance or a whole-game frame-rate gain.

## Scalar batch matrix arithmetic345

For the existing scalar Float4 backend only, `matrix::transform_points`
(0x001BABA0) evaluates each lane as `(x*row0 + row3) + (y*row1 + z*row2)` with
separately rounded float operations, as required by M9-D6. It classifies final
NaN bits using integer operations. A NaN cannot become finite through this
multiply/add tree; if any final lane is NaN, the entire vector is recomputed
with the unchanged strict Float4 helper before any output is stored (M15-D13).
This removes repeated intermediate payload selection for ordinary finite data.
Build flags continue to forbid contraction and fast-math. This does not enable
global ARMv7 NEON or alter other matrix helpers.

Keep descriptor fields captured once, unsigned guest strides and the original
post-decrement count loop. All input coordinates and matrix lanes for one point
are read before output, while rows and subsequent input are read again for each
point. Aliases into the matrix, later inputs and the descriptor retain their
original dependencies. Preserve all four output lanes and cumulative numeric
status under the game's untrapped floating-point execution. Qualification does
not claim equivalent trapping/fault order or asynchronous memory observation.

Actual ARM qualification346 compares the original and candidate with identical
production math flags:51,172 arithmetic/full-FPSCR cases and420 alias/stride
cases pass.347 restores unchanged343 diagnostic scopes and startup, omits the
oracle, and retains identical production matrix .text. The first and same-image
repeat both reduce full update and geometry CPU against both343 controls, with
zero CPU vertex fallbacks. Promote that exact candidate body; retain its code
identity, regression cases, raw captures and independent-input limitations.

## Task-update attribution351

The remaining 00011070 and 00011D00 costs are inclusive of virtual updates.
Read-only investigations349/350 establish their mutation order but do not
identify the expensive runtime targets. Before choosing a native rewrite,
measure the actual +4 early and +8 late callbacks in their respective complete
outer update-pass intervals. Include both per-node identity boundaries and
the four deleting-call sites in 00011D00/00011B90. Keep all guest statements,
return addresses, dynamic dispatch and child/sibling reloads in place. An
indirect target is read exactly once after the original guest return push.

Use aligned permanent target labels with explicit bounded overflow, preserve
incoming and outgoing numeric state/errno, and retain the existing outer
update scopes. Classify only complete same-thread calls within complete
passes. Use interval unions for nested callbacks and scheduler intersections
on cores 0-2; absent or partial data is unknown. These additional markers add
overhead, so this diagnostic cannot establish another optimization gain.
Keep its raw high-rate maximum-buffer Razor capture and its own SELF/ELF.

## Deferred audio publication353/354

Actual diagnostic353 resolves1185C8 to the translated168550 manager and
measures its deferred commit at168591 at0.686382ms/update. Per-buffer scopes
are frequent and add substantial overhead; their inclusive totals do not
establish removable self time or another production regression. The raw CPU
capture and its own images remain in Desktop/jsrf-razor.

Prepare the changed VoiceState records in registered-buffer order under the
existing API lock, before taking the mixer lock. Publish the prepared group
under one mixer-lock acquisition. Keep exactly the existing gain/spatial
arithmetic, pending-setting selection, buffer order and decoded-block rules.
Storage belongs to registered host buffer entries and grows only when a buffer
is registered, never during commit. Preserve immediate single-buffer publication.
Immediate listener changes may use the same group publication for3D buffers.
Take no additional lock or guest callback under the leaf mixer lock.

A mixer tick must observe the previous or next committed voice group, not a
partial mixture. Test concurrent all-left/all-right deferred groups with exact
PCM output, plus the existing deferred/immediate audio behavior tests. Actual
JSRF qualification must retain working audio, zero CPU vertex fallbacks, raw
high-rate/max-buffer CPU captures, matching symbols and unchanged resource
budgets. Compare identical diagnostic coverage; qualification remains pending
until the candidate is measured against the sound353 control.

## Late motion and attachment attribution355

The remaining 9E910 cost is not established by its model-preparation and pose
children alone. Instrument its entry and bounded state, primary, model-preparation,
pose, attachment and spatial-query regions without changing guest statements.
The broad layers region cannot safely hold one RAII scope: the original switch
at 9EBF6 enters its interior at 9F87B and 9F94C. Preserve those branches and
instead scope only the original calls to 5E7B0, 5EAF0 and 5EC20 in that region.
Their totals describe those calls, not all layer work. Scope the original
9FFE1 call to attachment simulation15520 inside its owning attachment region.

Require an exact inverse to raw generated source and all-goto checks against
every new initialized scope; reject unsafe-entry and rewritten-return negative
controls. Labels are immutable, four-byte aligned ASCII arrays. Retain numeric
state and errno through profiling calls. Remove unrelated deep sound353 markers
to limit overhead and fit the existing executable layout without enlarging it.
Select complete same-owner late-pass/function instances inside complete updates
and frames, intersect with scheduled cores0-2, and subtract unions for residuals.
Missing scopes remain unknown. Preserve the high-rate/max-buffer raw trace and
its own matching SELF/ELF; this is attribution, not a speedup comparison.

## Native attachment simulation15520: regression and revised boundary

Attribution355 selects the complete original00015520..00015B9A body. Preserve
reset/preparation, integration, chain/segment constraints, RNG calls, matrix
stack, all nineteen selected helper mappings and thirty-seven original return
PCs. Bounds and stream pointers may alias earlier outputs: preserve the original
load/store and helper order. Keep complete Cpu, aligned frame padding, original
return pushes and M14-D10 keeper/argument/switch/post-call residue. Helpers do
not call guest code or change the observer/base. Resolve guest base at each
write. No cache, point omission, math approximation or cross-frame state belongs
in this replacement.

Installation is startup-only under the same ownership lifetime as the model
walker. Require a null write observer and exact selected helper adapter/shape
mappings; respect custom owners, validate the translation/slot and ret_bytes=0,
and support idempotence and clear/reinstall. Observer or helper-selection
mismatch keeps the requested translated routine. This concerns a game-function
replacement and introduces no CPU vertex fallback or numeric admission.

The first native revision360 regressed local simulation CPU. Retain it as
baseline evidence and inspect exact ARM rather than discard the rewrite. The
qualified369 revision inlines original pushes/stores under the existing observer
contract and invokes the nineteen known signatures without constructing a
GuestFrame. Reuse xkrnl's authoritative argument layout/conversion; keep result
widening before post-call stores and the exact Cpu publication order. Restrict
this direct bridge to the qualified return and argument shapes.

Host differential evidence covers188 full-body fixtures and2413 helper cases,
with negative controls and GCC/Clang/sanitizers. Combined368 proves the revised
body/bridge on actual Vita, including full FPSCR and errno. Revised369 and its
same-image repeat371 measure lower local CPU against359 with identical scopes,
route and startup corpora. These are inclusive local measurements, not cumulative
project savings. Details and hashes are in the attachment simulation note.

Further x87 wrapper elimination remains experimental. ARM372 and376 expose
condition-flag differences despite matching values/exception bits; host tests
alone do not qualify them. Keep focused underflow/denormal/alias probes as well
as the full-body corpus. A combined qualification runner must report failure
when either phase throws; a prior successful phase cannot leave its result zero.
Do not mask or repair FPSCR to hide compiler comparison-order changes. Investigate
and optimize code generation, then measure the exact qualified image in JSRF.
