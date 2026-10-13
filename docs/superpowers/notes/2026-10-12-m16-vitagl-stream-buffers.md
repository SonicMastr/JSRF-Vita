# vitaGL stream-buffer allocation in actual JSRF

JSRF uploads each native draw's owned vertex and index ranges with
GL_STREAM_DRAW. The installed vitaGL BufferData path allocates mapped CPU
storage, delays reclamation of recently used storage, and copies with
sceClibMemcpy. NO_DMAC affects SubData rather than this primary upload.
This evidence does not establish how many bytes are copied to CDRAM.

The installed archive identifies source revision ed51b21c2882724e81ec77dc053a7927266922c6.
An isolated build of that locally available revision, with NO_DEBUG=1 and
scratch memory disabled, reproduces every installed object's allocated
sections and associated canonical relocation targets. Debug paths/archive
metadata are excluded. NO_DEBUG therefore reproduces the existing baseline;
it is not an additional optimization. The installed SDK archive is untouched.

Enabling USE_SCRATCH_MEMORY=1 changes only buffers.o text and vgl.o text/data.
Shader serialization, texture transfers, GPU allocation helpers and the
remaining objects retain identical allocated sections/relocations. The
pool allocator's source is unchanged. Stream/dynamic buffers use the existing
rotating mapped pool; its default size, reclamation protocol and compatibility
alignment wrapper stay unchanged. No single-buffer circular-pool speedhack
or additional memory allowance is enabled. This removes allocation/free work,
not the vertex/index copy. See the exact revision's buffers.c, vgl.c and README
in the privately frozen source bundle.

Private CPU75/76 link the actual source-built baseline/scratch archives.
The final link map verifies archive provenance; replacing LINK_LIBRARIES
alone originally left the static library's old interface dependency active.
Preserve that failed map, correct both properties, and freeze only after the
map selects the intended archive. Both capture-only link layouts reserve
the observed SCE metadata gap; production link policy remains unchanged.
Public CMake now links the path returned by find_library, binding archive
verification to the actual dependency rather than another bare-name lookup.

The unchanged serializer allows private cache rekeying through the public
cache encoder/decoder, using each actual archive SHA and the same compiler
identity. All118 current records retain identical binary payloads and pass
GXP framing/metadata validation; device SDK checks remain enabled. One legacy
record lacking compiler identity is skipped. Original cache files remain
untouched. No driver SHA or shader source is misrepresented to reuse a key.

| Observation | Source-built baseline CPU75 | Scratch-memory CPU76 |
|---|---:|---:|
| Actual PC capture duration, ms | 530.176 | 605.212 |
| Complete renderer scopes | 1 | 2 |
| Renderer mean inclusive wall, ms | 209.935 | 193.435 |
| Complete buffer-upload scopes | 1024 | 1177 |
| Buffer-upload mean inclusive wall, us | 47.14 | 30.97 |
| Uncaptured frame2401 FPS | 3.20 | 3.30 |

The average upload scope is34.308% shorter; the single uncaptured frame
reading improves3.125%. Capture duration and complete call counts differ,
scenes follow an unverified normal poll-script route, and inclusive marker
times include preemption. No exclusive CPU time, protected-scene gain or
production qualification follows. Both muted runs finish at210 requested
host seconds, restore configuration exactly and leave the application absent.
Native PC exports are clean. Raw traces, own SELF/ELF, actual archives, source,
cache provenance and hashes are under Desktop/jsrf-razor with the comparison
JSON and index.

The separate audio-active GPU77 records a26,951,724-byte SGX at display
frame2460. Its native model loads with zero data errors and warnings; own
SELF/ELF/source/archive/cache/HUD settings and hashes are packaged. The
application exits, configuration readback is exact, and HUD settings are
restored. Preserve the initial wrapper failure before application launch:
its renamed helper did not exist; the executed correction is retained with
the frozen initial script. GUI replay, image/hash/audio reference, memory
and production qualification remain open. The scratch library stays private.
