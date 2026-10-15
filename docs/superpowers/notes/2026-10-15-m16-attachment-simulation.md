# Attachment simulation: measured native boundary

Actual JSRF diagnostic355 completed180seconds through host0 on the devkit,
with88,911GPU draws and zero CPU vertex fallbacks. The maximum-buffer CPU
capture contains505,008process samples over1048.463ms. Fourteen complete
game updates contain28complete9E910calls. Only the owning Xbox thread's
scheduled intervals on cores0-2 are counted, within complete frames, updates,
late passes and target-function calls.

| Scope | Complete calls | Inclusive scheduled CPU ms/update |
|---|---:|---:|
| Late update pass11D00 |14|2.987380|
| Function9E910 |28|2.257028|
| Attachments9FF29..A0008 |28|0.963520|
| Simulation15520 at9FFE1 |56|0.869902|
| Model preparation9FC1B..9FC6A |28|0.422225|
| State9EBC3..9EF77 |28|0.307638|
| Pose9FC6A..9FCD8 |28|0.240467|
| Primary9EF77..9F0E1 |28|0.160431|
| Spatial pairA0083..A00B3 |28|0.032197|

Subtracting the union of measured child intervals leaves0.130551ms/update
inside9E910. The attachment call is nested under the attachment region;
inclusive rows cannot be added. Diagnostics are included. This is attribution,
not another optimization gain, production FPS or cumulative CPU percentage.

The13static layer callsites targeting5E7B0/5EAF0/5EC20 produced no exported
bars in this window. Their cost is unknown. A broad layer scope would be
invalid: the raw switch at9EBF6 jumps into its middle at9F87B and9F94C.
The private source instead scopes individual original call macros. An exact
inverse restores raw shard07 byte for byte. The all-goto check covers225gotos,
155labels and21scopes, with no illegal entries; unsafe-entry and rewritten
return-address negative controls are rejected. The Vita compiler also accepts
the unchanged branches. Eleven static ASCII labels are four-byte aligned in
the actual ELF. Deep sound353 markers are removed from this diagnostic.

Select full attachment simulation15520 for native implementation before the
smaller pose batch or spatial-query duplicate elimination. Its measured cost
includes19already-native math/matrix/RNG helper targets, so0.869902ms is an
upper bound on this boundary's contribution, not promised removable time.
Keep target preparation, integration, along-chain and cross-chain corrections,
queued constraints and history updates in their original sequence. Do not
skip points, updates or RNG advances. Qualify complete Cpu, guest memory and
stack residue, ordered helper entries, aliases and numeric state against the
original generated body before an actual JSRF comparison with identical scopes.

The private356 candidate now implements the whole function as structured
phases, with compile-time helper calls and the original guest frame/residue.
It passes188fixtures under both generic and specialized helper-call policies
in Clang and GCC with address/undefined-behavior sanitizers. Comparisons cover
complete Cpu,3MiB guest memory including stale stack bytes, ordered helper-entry
Cpu and host exception flags; all19helper targets and37static callsites execute.
Cases include reset/normal updates, independent descriptor totals, different
chain/segment/entry counts, stack alignments, overlapping descriptor/matrix
outputs, zero/non-finite/subnormal inputs, four rounding modes and repeated
updates. A deliberately empty candidate fails the stack/return contract.

These are host-only qualification results. The candidate requires a null
write hook and the exact selected helper mappings. ARM numeric qualification,
installation ownership checks and actual JSRF performance comparison remain
required. It is not installed or adopted. Clang's sanitizer runtime is absent;
the sanitizer result comes from GCC, without downloading anything. An earlier
repeated-update fixture omitted the caller's ECX/ESP setup and crashed; that
fixture was corrected before the passing188-case runs.

Evidence is outside Git under
`Desktop/jsrf-razor/JSRF-Razor-GLES2-gpu-only-measurement-v355-20261015`:
`RESULT.md`, `late-detail.md/json`, raw`CPU-pc-sample/cpu.rzr`, exported database,
matching`eboot.bin`/`jsrf-native.elf`, source inverse, build and alignment records.
The96-file seal is
`685504b97f8be823a76507bfc353892256af6423213f60ed9dcf5df73ba8ee09`.
SELF SHA256:
`65d1500d6a149ec6328a2f5d627f0470aefb080b3fa88f4e5dab6d95ff5749c5`.
ELF SHA256:
`d55e48ac30807b5f9ab26dc6f42cf39bdbb50d475b48bf01bc24590f2f199f51`.

The owned app is absent and the original options/HUD were restored and read
back. The launch monitor's known software-breakpoint exit-1 was accepted only
after normal`run-for elapsed` and confirmed app absence; the game's numeric
exit code was not observed. Existing GPU workflows remain available. No new
GPU trace belongs to this game-thread-only investigation.
