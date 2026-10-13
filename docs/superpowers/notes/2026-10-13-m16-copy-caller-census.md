# M16: actual JSRF copy callers and memory placement

CPU103 identifies the bulk copy callers in actual JSRF. Draw-buffer uploads
account for 39.87% of observed bytes and `FrameList::append` for 32.93%.
The upload destination spans are in uncached main RAM, not CDRAM. This makes
geometry ownership and upload reuse the next target. No optimization result
or public runtime change is claimed from this observer run.

## Observer and capture

The private linker wraps `sceClibMemcpy`, including the linked `memcpy` thunk,
and forwards the original pointers and size to the original routine. It
records global process calls during renderer frames 2300–2307, closes at 2308,
drains finite in-flight writers and writes an exclusive output file.

A fixed 256-slot table records return sites, call counts, byte counts, maxima
and six size bins. Atomic publication handles concurrent writers without
waiting on metadata initialization. Bounds counters check whether each
requested source/destination span lies in the first sampled block mapping.
Only the first live pointers at a site are queried through VitaSDK's
`sceKernelGetMemBlockInfoByAddr`; later calls outside that mapping stay
unclassified. Counter overflow and a full table are explicit failures.

The lost-record RED control fails. GREEN passes concurrent counts, collisions,
range bounds, inactive windows, overflow and table-capacity checks. The actual
warning-free build runs with the same scanner, scratch-memory vitaGL/GLES2,
priority 160 workers on cores0/2, renderer core1 and unpinned producer as CPU98.
Numeric rules, original copy semantics and memory/pacing limits are unchanged.

The census reports 371,411 calls, 113,768,076 bytes and 65 return sites across
eight renderer frames: 14,221,009.5 bytes per observed frame. There are zero
dropped records and no overflow. A later clean PC capture retains 428,184
samples and 1,345 resolved functions. Run-for completes, the owned app is
absent and configuration readback matches exactly. The breakpoint-monitor
exit is recovered; the guest exit code is unobserved. Observer timings are
excluded from performance comparisons.

## Caller binding and traffic

The first host lookup incorrectly treated runtime return addresses as ELF
addresses. That failed analysis is retained as a diagnostic. The corrected
lookup uses the public `tools/razor/razor_self.py` runtime mapper: own SELF
digest, module fingerprint and ordered segment sizes/permissions must match.
It maps every return site to the exact relocated symbol, then matches the
own ELF's name and size to locate the call instruction. All 65 sites resolve.

| Site | Calls | Bytes | Share of observed bytes |
|---|---:|---:|---:|
| Draw vertex BufferData, return 0x810f5561 | 4,716 | 40,753,256 | 35.82135% |
| FrameList::append, return 0x816d38e9 | 4,816 | 37,469,068 | 32.93461% |
| Custom-shader uniform upload, return 0x817991cb | 4,660 | 5,702,976 | 5.01281% |
| Native fallback output copy, return 0x816e9281 | 1,504 | 5,284,960 | 4.64538% |
| glUniform4fv staging, return 0x8179bc35 | 10,142 | 4,642,368 | 4.08055% |
| Draw index BufferData, return 0x810f558f | 4,660 | 4,611,174 | 4.05314% |
| xd3d8 write_indices, return 0x810daf77 | 7,604 | 4,607,322 | 4.04975% |

The two draw-upload return sites are inside `Gles2Backend::execute` because
intermediate callees tail-call the copy routine. Its own ELF instructions at
0x8108155e and 0x8108158c call the BufferData function pointer with ARRAY_BUFFER
and ELEMENT_ARRAY_BUFFER respectively, and STREAM_DRAW. The source is the
draw-buffer upload step. The custom-shader site maps to vitaGL's
`upload_uniforms()` at `custom_shaders.c:1402`; these bytes are uniform copies,
not another geometry upload.

The draw uploads total 45,364,430 bytes, or 5,670,553.75 per observed frame.
Every source and destination span at both sites lies in its sampled block.
Their destinations are mapping 0x70100000, size 209,715,200,
type 0x0c208060: `SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE` in the installed
VitaSDK `psp2common/kernel/sysmem.h`. CDRAM's type is 0x09408060. Address alone
would misclassify this mapping. The sampled source is cached main RAM.

The recorded mapping size is an existing devkit allocation, not a production
memory qualification or permission to increase a budget. Other sites have
only first-block examples; no exhaustive memory-type census or unwrapped
kernel-internal copy count is claimed.

## Next experiment

Inspecting the same vitaGL source establishes an available pointer-view API:
`vglBufferData` changes the bound VBO's pointer without copying. Its use needs
existing GPU-mapped driver storage and the original GPU lifetime. The raw
recording arena is mutable after queue recycling and cannot simply be borrowed.

A private next experiment can upload the owned original frame arena once,
retain the existing scratch-pool lifetime, and bind draw-relative views into
that driver-owned upload. Vertex and index view objects must remain distinct,
relative attribute offsets remain zero, and renderer-generated CPU fallback
storage must keep its separate upload until its ownership is redesigned.
The installed source's map/unmap, scratch flags, draw use and deletion paths
must be checked before execution. Tests must prove exact view ranges and
subsequent-frame ownership; actual JSRF CPU/GPU traces and unchanged gates
must decide whether it is worth adopting. No copy may be removed by exposing
guest or recycled frame memory to unfinished GPU commands.

## Artifacts

Desktop/jsrf-razor/Copy-Census-JSRF-Capture.md links CPU103's raw trace, own
SELF/ELF, corrected analysis and qualification. The complete package is
JSRF-Razor-GLES2-GPU-vertices-v103-20261013, with frozen sources, test logs,
counter output, failed unrelocated analysis, own archive/cache and hashes.
Preferred CPU92/GPU93 and scanner CPU98/GPU99 remain available with their
own symbols. No clean timed PFT timeline or GUI verification is claimed.
Stable 60 and image/hash/audio/host-memory/full-coverage gates remain open.
