# M16 sound-update attribution and grouped voice publication

Diagnostic353 resolves the sound-manager call and isolates deferred voice
publication as a concrete game-thread target. Candidate354 stages the same
voice calculations and publishes their results with one mixer-lock acquisition.
The first hardware comparison completes, with a small commit-time difference
that does not establish a repeatable performance gain.

## Actual JSRF control353

The180-second host0 run completes with89,035 GPU draws and zero CPU vertex
fallbacks. The raw maximum-buffer1000ms CPU capture contains531,039 samples
over1041.544ms. Matching optimized SELF/ELF, native symbol metadata, exact
generated-source inverses and CPU analysis are retained under
Desktop/jsrf-razor/JSRF-Razor-GLES2-gpu-only-measurement-v353-20261015.
Original options/HUD restoration and owned-app absence are verified. The known
Razor software-breakpoint monitor exit(-1) is recovered only after the normal
run-for completion and process absence; the game's exit code is not observed.

Fourteen complete update/early-pass intervals give these inclusive scheduled
game-thread costs on cores0-2:

| Scope | Complete calls | CPU ms/update |
|---|---:|---:|
| Early virtual site1185C8 |14|4.665455|
| Executed translated manager168550 |14|4.657017|
| Manager buffer virtual site16857E |98|3.917993|
| Executed buffer wrapper16CFF0 |2716|2.852293|
| Wrapper's base-update site16CFF8 |2716|1.583566|
| Executed base update16B720 |2716|0.502889|
| Manager deferred-commit site168591 |14|0.686382|
| Manager DoWork site168596 |14|0.002970|

These costs overlap. The function-entry and call-boundary markers around
thousands of buffer invocations add substantial overhead;353 must not be
compared with352's1.268613ms outer call as a production regression. The number
of wrapper invocations is194 per complete update, not194 calls directly from
the manager's seven immediate virtual calls. Static call-site labels do not
resolve their virtual targets. Function labels establish execution of those
specific translated entries. No audio work or inactive-buffer update is
removed based on these inclusive totals.

The93-file353 evidence seal is
5d5ec0b6b28e42f86f2814dccc5a446d8e998caf0b8ebffd9cd82c926604d4bc.
SELF:d1d39dbd48ca6bbd7c2b4d5c86470561b1cadbe610916d429c693ec9798fbe4d.
ELF:b6fe2cb38d451935bc85b57b8bec186411768c7702cca6d779693ec49a314d42.

## Candidate354 contract and tests

The original commit loops over registered buffers and calls publish for every
pending source or listener-affected3D buffer. Each publish calculates the voice
state, acquires the leaf mixer lock, updates one voice and releases the lock.
A mixer tick can therefore observe some old and some new committed voices.

Each registered host entry now has reusable staging storage. Commit applies
the same pending settings and calculates the same VoiceState values in the
same buffer order, under the existing API lock. It then acquires the mixer lock
once and updates the prepared entries in that order. The immediate listener
path uses the same group operation; individual buffer publications retain their
existing path. Staging grows only at registration and adds no per-commit heap
allocation. Lock order, gain/spatial arithmetic and decoder invalidation remain
unchanged. This changes publication granularity; it does not skip voices or
cache approximate gains.

A concurrent PCM test pans96 identical tiny looping buffers together through
40 deferred commits. A rendered tick must contain the complete old or new
group. The original fails with856,854 mixed old/new sample frames in the
bounded test. The candidate passes, including the exact3071/0 or0/3071 stereo
levels. The earlier longer red run also fails; its larger count is not a
performance measurement. All47 xdsound tests/780 assertions pass on both x64
and x86, with warning-free builds.

The warning-free Vita build retains the control353 generated scopes and all
other compiled source hashes. Freeze validation identifies exactly one changed
compiled source:libs/xdsound/src/mix_engine.cpp. Matrix production text remains
qualified345. The first freeze attempt stopped on a missing evidence-copy file,
before deployment, and is preserved separately; the successful freeze includes
that CMake input and passes the complete identity checks.

Candidate354 SELF:
3dcb5dfd5158abb6aff8547d04b89f5db9249bfb6027c2890cd273377b2f86fc.
Candidate354 ELF:
e46a3a2e53e70c19e8ccacb96d74268864f90bad7a9b7c6f5e252cec33e912d1.

## Actual JSRF candidate354 and comparison

The180-second run completes with90,081 GPU draws and zero CPU vertex
fallbacks. The maximum-buffer CPU capture has528,587 samples over1042.411ms.
Original options/HUD restoration and owned-app absence are verified, with
the same qualified monitor-exit limitation as353. Fourteen complete updates
contain the same counts per update: one commit, seven immediate manager
virtual calls and194 executions of each scoped buffer/base wrapper.

| Same diagnostic scope | Control353 CPU ms/update | Candidate354 CPU ms/update |
|---|---:|---:|
| Deferred commit168591 |0.686382|0.668547|
| Outer sound call1185C8 |4.665455|4.241592|
| Manager virtual calls16857E |3.917993|3.515939|
| Buffer wrapper16CFF0 |2.852293|2.509895|
| Base wrapper16B720 |0.502889|0.441135|

The commit difference is2.60%, about0.017835ms/update. Other unchanged-code
scopes vary10-12%, so this single pair does not establish a repeatable speedup
from grouped publication. Equal counts do not prove equal inputs, cache state
or scheduling. Do not claim the outer sound reduction as the batch's isolated
gain, extrapolate to FPS, or add it to prior stage percentages. The coherent
publication behavior is established by the failing/passing PCM test; a larger
game-thread optimization remains necessary.

Desktop/jsrf-razor/JSRF-Razor-GLES2-gpu-only-measurement-v354-20261015 retains
the raw capture, matching images, comparison353-354.md/json, original/candidate
audio source, compile-source isolation proof, host red/green logs and closure.
Its107-file evidence seal is
1ef6bc8400fba1c05d46d08fcb6ea8965a3e0b520f3d96f5a3a89644cb6093c5.
No new GPU trace belongs to this game-thread task; the existing workflows remain.

## Remaining late-update investigation

The separate read-only late353 report maps attachment simulation15520,
ordered motion layers before9FC1B, repeated spatial lookup6AAA0 and duplicate
integer angle queries. No candidate timing follows from that source work.
The352 model-preparation block9FC1B..9FC6A and pose block9FC6A..9FCD8 are adjacent
and disjoint. Their selected-region residual inside9E910 is approximately
1.547855ms/update; it is not attributed self time. Measure attachment/motion
occupancy before choosing a larger native boundary.

No cumulative original-versus-current CPU percentage is established. Existing
347 measurements remain11.17-11.94% lower whole-update CPU against340, including
24.61-24.74% lower geometry CPU. Other stage-local percentages cannot be added
to those figures.
