# Batch private native-call stack writes

The warmed JSRF stage-specialization runv38 samples the native call bridge at
5.27%, store32 at6.24% and note_write at4.89%. These are named PC shares, not
exclusive function durations. The serial bridge writes its private keeper and
switch save area through individual dword calls even though no guest callback
can observe it until the complete area is ready. M14-D10 requires its residue
bytes and callback stack floor; removing the residue is not an optimization.

The candidate batches contiguous register-save words and disjoint copied
arguments with memcpy when the M13-D11 hook is null. Fixed local arrays keep
the exact descending-save layout. Tracking uses the original descending
per-dword writes and ascending argument copies, invoking the hook before each
mutation. Return-address relocation, callee pops, kept registers, floating
results and the nested callback stack floor remain unchanged. No translation
compiler flags, generic store helper, numeric contract or memory cap changes.

The new regression checks run on the serial baseline first:3,032 assertions
pass. After batching, targeted native checks pass33 cases/545,065 assertions
on x64; the platform's existing stack-size capability case explicitly skips
its unsupported64-bit query. Tests cover128 unaligned/result/pop/argument
combinations plus adapter residues, hook address order and old bytes.

The paired actual Vita benchmark retains the frozen serial source and uses
nine alternating300,000-call rounds at-Os. Stack bytes and complete CPU state
match across128 combinations. SDK core0 affinity is verified by readback.
The median falls from412,427 to222,684us, a46.0% local improvement exceeding
the unchanged5% gate. An earlier bare mask1 was rejected; a second test assumed
the affinity setter returned zero, but observed its old mask. The qualified
run uses SCE_KERNEL_CPU_MASK_USER_0 and verifies the resulting mask separately.
Neither earlier run qualifies affinity or the performance gate.

Actual JSRF text grows196 bytes, from10,800,828 to10,801,024. Own benchmark
sources/SELF/ELF/reports/hashes are indexed under
`Desktop/jsrf-razor/JSRF-Razor-bridge-benchmark-green-v2-20261012`.
Actual JSRFv39 completes50 virtual seconds with unchanged86,227GPU/9,575CPU
draws and guest peaks. Garage13.22/13.38/13.30FPS is essentially unchanged
from warmv38's13.23/13.34/13.30. The clean CPU export contains201,048 samples
over563.298ms and1,245 resolved functions, with matching SELF/runtime identity.
Bridge share falls from5.27% to4.20%; store32 and note_write remain prominent.
These shares are not exclusive timed durations. x86 targeted checks pass six
cases/3,075 assertions, warning-free.

Separate GPUv40 completes the same route and retains a full SGX at display3060,
15,295,536 bytes, with zero native-loader data errors/warnings. Capture affects
window2821 (7.23FPS); later2881/2941 run13.40/13.30FPS. Exclude the affected
window from performance comparison. GUI/replay and known PMON
correlation remain open. Both packages retain their own SELF/ELF/source/cache,
raw captures, diagnostics and hashes under Desktop/jsrf-razor. Configuration
and HUD restoration are exact and no application remains. The local bridge
gain does not establish whole-game FPS, hashes, art, audio, production memory
or stable59.94Hz acceptance. Next prioritize the measured rendering cost.
