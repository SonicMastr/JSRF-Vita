# M16 configurable texture backing and startup budget

The earlier live observer measured approximately 19 MiB / 230 images, beyond
the diagnostic's 4 MiB / 128-image pool. The CPU heap already supported other
capacities, but the native mapped allocation was fixed at 4 MiB. Enlarging only
the planner would allow writes past the backing allocation.

## Budget contract

`create_gxm_diagnostic_backend` now accepts an optional final `GxmTextureBudget`.
The immutable value configures both `TextureHeap` and the one persistent writable
CDRAM block. The default stays 4 MiB / 128 images. Qualification candidates are
bounded to positive, 256 KiB-aligned capacities through 32 MiB and 1..512 images;
invalid values return an error before GXM initialization. This alignment matches
`MappedMemory` and the SDK CDRAM allocation contract (graphics guide 3.2).

Before descriptors/allocation/upload, the backing checks every write, COW copy
source, sampled image and color/depth attachment against its capacity with
overflow-safe bounds. Revision ownership, fragment retirement, padded native
mips and direct texture storage stay unchanged. There is no grow-on-demand,
per-draw allocation, extra pixel staging pool or repeated static texture upload.
`GXM texture budget` reports bytes, image limit and writable CDRAM storage.

## Test-first and actual hardware

Two host regressions initially failed ten assertions for invalid budgets and
backing bounds. A Console Size device test then failed with the former heap's
`GXM texture image or byte budget exhausted`. After implementation, normal and
Razor candidate probes pass in both geometry pools with:

- An 8 MiB smoke heap and a separately backed 161 MiB guest-memory reservation.
- A 24 MiB / 256-image candidate retaining 230 images / 21,186,560 native bytes.
- Correct reference pixels from image 230, stored beyond the former 4 MiB extent.
- 1,024 uploaded bytes and zero additional upload bytes on unchanged reuse.
- Atomic image-count and byte-budget rejection, followed by rendered recovery.
- Exact restoration of 252,706,816 user / 117,440,512 CDRAM /
  27,262,976 contiguous free bytes after each context/reservation teardown.

The default normal and Razor suites also pass both pools: 1,588 frames /
1,654 scenes, including compressed/mip sampling, COW, targets, fixed vertices,
points/lines, and pressure recovery. Default texture counters remain 6,412 upload
/ 11,040 initialization / 6 COW / 848 preserved bytes, with zero remaining images.
Windows x86/x64 and Linux GCC/Clang each pass 78 selected cases / 5,355 assertions.
Final normal/Razor GXM/native and probe builds are warning-free. The original
devkit memory setting 1 was restored after tests and verified with only the shell
running.

## Main-RAM constraint found by a stronger startup model

The small smoke executable does not represent the complete native host. A second
probe uses the actual host's 64 MiB heap and 512 KiB main-thread stack, reserves
161 MiB for guest memory, and additionally reserves the difference between the
current native/probe ELF load footprints. Rounding each PT_LOAD size to 64 KiB is
a conservative model assumption, not a claim about loader allocation granularity.
The measured rounded footprints are 19,922,944 versus 851,968 bytes; the shadow
reservation is 19,070,976 bytes. Exact ELF identities and calculations stay in
the private artifact bundle.

This leaves 6,291,456 user bytes before context creation. Both geometry pools
fail GXM mapped-memory allocation with `0x80024302`; partial initialization and
all reservations restore memory exactly. This is a conservative standalone
startup failure, not an observed real-game host crash. It demonstrates why the
successful small candidate cannot qualify full-host memory. Main-RAM/code/heap
footprint must be addressed and the actual native host tested before adoption;
the existing eight-MiB free-RAM floor has not been relaxed.

A later [USSE-storage change](2026-10-11-m16-gxm-usse-memory.md) makes this same
model initialize and render by using uncached contiguous main memory for the
fragment patcher's unchanged 3 MiB reservation. Its signed free-user balances
are still negative, so successful initialization does not qualify complete-host
headroom. The failure above remains the original pre-change evidence.

A symbol-size scan groups approximately 11.3 MB in translation/runtime-named
functions. This suggests generated-code density as the next optimization target;
it is not a CPU hotspot measurement. The fresh default Razor frame-1475 capture
is 4,649,424 bytes, SHA256
`1089f2232e73edd8f5b316ff0508023281b9a9bd76ae7f187d05aafdd8c8bc6b`.
Occam loads this capture but again rejects GPU-model export with “This model
type cannot be exported.” No GPU timing inference follows.

Production texture defaults, later-route residency, live 18/2 shader parity and
real-game GXM remain open. No bandwidth, GPU-cycle or FPS gain is inferred from
allocation counters or readback tests. Packages, matching ELF/SELF/banks/SDBs,
logs and source overlay remain private with immutable hash inventories.
