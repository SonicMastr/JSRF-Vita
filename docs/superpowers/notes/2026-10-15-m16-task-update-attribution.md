# Actual task-update callback attribution351

The previous 00011070 and 00011D00 measurements included their virtual
callbacks. Investigations349/350 establish that these are distinct ordered
task-tree passes, not interchangeable lists. The early pass reloads children
after its +4 callback and siblings after recursion. The late pass captures
the next sibling before its +8 callback, rereads killed flags and children
afterward, and destroys killed subtrees in order. Neither source inspection
justifies caching the tree, deleting resets or merging these passes.

351 adds bounded target markers at those two virtual-update sites, both
per-task identity calls and the four deleting-call sites in 00011D00/00011B90.
Every indirect target expression remains after its guest return-address push,
evaluated exactly once. Reversing the eight transformations and removing the
new include reproduces the frozen340 shard byte-for-byte. Tests cover three
independent label registries, alignment, stable names, explicit overflow,
aliased target/return slots, full Cpu/memory, failed pushes and numeric/errno
preservation. An early-target-read mutant fails the alias test. Synthetic
analysis checks nested unions, scheduler gaps, discovered entries without
names and wrong-owner/partial/outside-pass exclusions.

The warning-free Vita build retains the fixed executable layout and existing
matrix348/collision342 paths. An actual180-second JSRF host0 run closes with
88,389GPU draws and zero CPU vertex fallbacks. The requested1000ms maximum-
buffer capture exports1048.804ms and525,881process samples. CPU CLI sampling
rate is fixed by installed Razor3.60; there is no exposed rate override.
The application is absent and original options/HUD are verified restored.
The launch monitor's known software-breakpoint exit(-1) is recorded as
recovered only after normal run-for completion and process absence; this
does not claim an observed game exit code.

Fifteen complete same-owner updates/passes are contained in complete frames:

| Pass / scope | Calls in those15 updates | Inclusive scheduled CPU ms/update |
|---|---:|---:|
| Early00011070 |15|3.421354|
| Early callback00118610 |15|1.486518|
| Early callback00080340 |30|0.246157|
| Early callback000B5E70 |15|0.236447|
| Early identity |900|0.123130|
| Late00011D00 |15|3.801631|
| Late callback00080BD0 |30|2.312180|
| Late callback000AE430 |15|0.239080|
| Late callback00094AB0 |30|0.214957|
| Late identity |900|0.128028|

No complete target call overflowed the64-entry phase registry. Deleting calls
were instrumented but not observed within these complete passes. The residual
outside observed child unions is0.616394ms early and0.588125ms late, including
diagnostic lookup/marker and traversal work. It is not measured walker self
time. PC HitCount remains process-wide and cannot supply per-phase CPU time.

These additional markers increase overhead. Do not compare the parent means
against347 as a production regression or add inclusive target/category totals.
The result selects two callback bodies for the next investigation, rather
than a small task-walker rewrite. Original00118610 is a23-byte wrapper around
00117FC0,00118170 and a tail to001185B0. Found00080BD0 is a3203-byte update body,
verified in recomp_manifest.txt at origin game data@0x001CD000. Its target
address is measured even though the exported function CSVs do not name it.
Their descendants remain untimed here; no gain is attributed to a future
rewrite.

Evidence lives outside Git in Desktop/jsrf-razor/
JSRF-Razor-GLES2-gpu-only-measurement-v351-20261015: task-callbacks.md/json,
CPU-pc-sample/cpu.rzr and cpu.db, own eboot.bin/jsrf-native.elf, build-evidence,
source inverse and tests, both source investigations and closure-verified.json.
The161-file SHA256.json seal is
4b5b7ca6770e1f7aaa61aa8eb4ef35cda525cff1658185f3d2a2eb2338bd5137.
SELF:3dc4c389b7b915a7ff79cec4a723cbcc428da123d93e08f82db2ed76233f943d.
ELF:5924c5694949f3320e3d919a4ce82239cf7734408cc77626b32b6c127c88a69d.
No new GPU trace, production FPS result or additional optimization gain is
claimed. Existing GPU workflows and earlier traces remain available.

## Focused descendants352

The first352 diagnostic attempt linked but failed SELF packaging: segment0
had insufficient room for4892bytes of SCE data before segment1. It never ran
on the devkit. The focused build removes unrelated material/draw markers in
shards02-06 and the351 per-node markers; it retains the340 update/frame parents.
No segment placement, memory budget or runtime policy changed. Frozen source
inverses verify93 original call-macro wrappers and two whole-region scopes.
The final image verifies all57 new labels and four required parent labels at
aligned loaded addresses, and keeps the qualified matrix .text unchanged.

The180-second actual JSRF run completes with90,652GPUdraws and zero CPU vertex
fallbacks. A maximum-buffer1000ms request exports1032.479ms/500,729process
samples. Application absence and original options/HUD restoration are verified.
Fourteen complete updates/passes are contained in complete frames:

| Scope | Calls in14updates | Inclusive scheduled CPU ms/update |
|---|---:|---:|
| Early00011070 |14|2.762099|
| Early child001185B0 |14|1.297651|
| Its virtual call at001185C8 |14|1.268613|
| Early child00118170 |14|0.237607|
| Its virtual call at00118306 |98|0.189745|
| Early child00117FC0 |14|0.028670|
| Early child00118410 |14|0.006640|
| Late00011D00 |14|3.096068|
| Late child0009E910 |28|2.265839|
| Model preparation0009FC1B |28|0.455420|
| Whole21-point pose batch0009FC6A |28|0.262564|
| Late state dispatch at00080C0C |28|0.017295|
| Late child0008B200 |28|0.015498|
| Late child0009CFF0 |28|0.007018|

The0.262564ms pose batch is a concrete native-fusion opportunity, but the
larger0009E910 body still owns substantially more work outside it and the
separately scoped model preparation. These regions are inside0009E910; their
costs must not be added to that parent. This evidence rejects treating the
entire2.31ms late callback as removable through the21-point loop alone.

00118610's three children lead into the sound manager. The larger early
cost is concentrated at001185C8, not the small scalar parameter-update loop
00118410. That virtual site's runtime target was not labelled in352, so its
target remains unobserved here. Static vtable evidence gives a specific next
candidate: calls.csv records001E3A8C ->00168550. The latter's92-byte body loops
over registered wrapper objects via slot+0x10, then commits deferred settings
at00168591 and calls DirectSoundDoWork at00168596. This source association
does not establish which of those descendants owns the measured1.268613ms.
Do not remove working audio, rate-limit updates or call the whole cost mixing.

352's different diagnostic coverage precludes production comparisons against
351/347. Marker overhead is included; PC hit counts remain process-wide.
The next rewrite must be chosen from the larger pose-update work or the
resolved sound-update descendants, rather than from an unmeasured wrapper
or the already-small scalar parameter loop. Existing production update gains
remain the11.17-11.94% measured by347 against340;352 claims no new saving.

Desktop/jsrf-razor/JSRF-Razor-GLES2-gpu-only-measurement-v352-20261015 contains
update-detail.md/json, raw CPU capture/db, matching images, both first-level
source investigations, build evidence/inverses, analysis tests and closure.
The110-file seal is
3d5901ab36cfbbf9033c4e932fbc4c0122b6dd23a5c75041599e20c16128b26e.
SELF:dcab60417f45ce75982616ea62bebe1ec78945ad1d0d1aecef162c984cd40114.
ELF:981ddd17db8b23a5cc2ec909d476fc12926d6432d2f9016e018578ddfc259372.
