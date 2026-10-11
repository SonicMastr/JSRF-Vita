# M16 native GXM compressed-texture qualification

## Behavior and SDK facts

The actual GXM RHI accepts level-zero sampled BC1 and BC2 alongside RGBA8.
SDK `gxm/texture.h` excludes block compression from linear/tiled storage.
SDK `sce_texture_core/common/swizzle.cpp` and `gxt_util.cpp` establish a
power-of-two padded 4x4 block grid, Y-first Morton ordering and packed remaining
rectangular bits. `sceGxmTextureInitSwizzledArbitrary` keeps logical NPOT sizes.
Images retain 16-byte base alignment, including a singleton eight-byte BC1 block.
Only dirty revisions reorder encoded blocks directly into CDRAM; there is no
RGBA expansion or per-draw texture upload. Existing fragment retirement,
copy-on-write, atomic admission and fixed texture budgets remain in force.

The initial device run `gxm-bc-v1` exposed a BC2 compatibility defect: ascending
endpoints produced red 128 for selector two instead of the independent BC2
reference's 85. The native UBC2 path selected a three-color palette. The upload
now exchanges ascending endpoints and XORs selector bit zero (0/1 and 2/3),
preserving BC2's mandatory four-color result. Equal endpoints select color zero;
explicit alpha stays unchanged. BC1 retains its three-color/transparency rule.
The existing 2/255 pixel tolerance was not changed. Pure tests independently
enumerate rectangular block addresses, guard padding and check normalized
endpoint/selector/alpha bytes; device references check resulting colors.

## Device and host results

Normal `gxm-bc-v2` and Razor `gxm-bc-razor-v1` pass both main-memory and CDRAM
geometry pools in Console Size mode. Each main context submits 948 frames /
1,026 scenes, including the existing 362 raster frames and 44 target frames.
The compressed checks add 30 frames and pass 69 point references per pool:
BC1/BC2 rectangular, NPOT and partial-block sizes, explicit alpha, all palette
selectors, equal endpoints, unchanged reuse, same-frame revisions and fragment
retirement. Existing general/specialized combiner checks still pass.

The whole-run texture counters are 2,056 uploaded source bytes, 2,800 initialized
native bytes and three copy-on-write images. Compared with target qualification,
compressed checks add only 808 encoded source bytes, 944 padded initialization
bytes and two revisions. Static reuse adds zero uploads; target checks still add
zero CPU image traffic. These counters describe software writes, not measured
bus bandwidth. All three memory totals restore exactly after each teardown:
user 252,706,816, CDRAM 117,440,512 and contiguous 27,262,976 free bytes.

Private normal/Razor actual-RHI native probes pass 55 native/owned-CPU pixel
cases per pool with maximum error 0/255. Six new cases pair three native vertex
bank entries with BC1/BC2 full combiners, including BC2 linear sampling.
Pressure checks retain 32 native pairs and report 62 GPU / 31 CPU draws,
one bank miss, one numeric rejection and 29 budget rejections. Generic and
specialized fragment paths each retain 32 native plus 32 fixed blend pairs.
Memory restores exactly in these probes too.

Windows x86/x64 selected tests each pass 79 cases / 3,428 assertions. Linux
GCC/Clang each pass 103 / 31,190, with headless GPU skips. Normal/Razor SDK
smoke and empty-bank native hosts build warning-free. Logs preserve the initial
test-first admission failure, incorrect new Morton expectation and the actual
BC2 device failure alongside the corrected runs.

## Capture, identities and remaining gates

The Razor build triggers after display frame 350, immediately before the first
compressed frame. Its fresh SGX capture is retained privately. Occam loads it
but SQLite export reports “This model type cannot be exported.” Automated GPU
cycle analysis remains blocked; these runs establish no game FPS gain.

Private artifacts live under `jsrf-m16-profile-20261010` outside the checkout.
Matching SELF/ELF packages and identity records use the four run names above.
Fixed/native/material banks, GXP/SDB identities, private probe sources, renderer
sources, logs and the capture are frozen in `gxm-bc-qualified-inputs`.
The frozen source differs from the compiled source only by documentation and
the explanatory M16-D8 source citation added after device qualification.
Inventory SHA-256: `56a1c5715a8c93bef486e9e989dc13192d0221cef897e513dd7aa6b6ad00ce64`.

| Artifact | SHA-256 |
|---|---|
| Normal BC SELF | `ab8782083a46f1423518140e91e33a66f84a2320923cf05446337174563e8cf8` |
| Normal BC ELF | `e21c559c9bb73b70d7c5b92659d8b3dc2fced4d0aa67d5f4b52c076412584257` |
| Razor BC SELF | `c5892a3712956cc07f63eed8e410b07086a2280c3b1fa268fe8250569f4ddb5d` |
| Razor BC ELF | `d6f8e366b55147b9d2d371b54a0e685ce8152b420d033da4b092e25240fdb04a` |
| Normal native SELF | `8d875dbfcc41317f228977e537ded110c7153399d63dfb6174a9f4efa2916733` |
| Normal native ELF | `f438907f829eb14d4bb7f5bc20d45a707cb3c65a1a9e429ebdf025906a0fe27b` |
| Razor native SELF | `bc8d760d361ac3b873a68d2122e417f69548972a4a7d43dba71727324ecb55df` |
| Razor native ELF | `52f4cc36325242748d45aa35d7c958b1a5e0c7f576fd8b6c7c863db5c637e702` |
| BC SGX | `a1cbe692f2921b864cce63961241ca000e1e6e4e9d3ebfda3e713b1fa3048b58` |

The devkit's original memory setting 1 was restored and read back after reboot;
the process list contained only SceShell (PID 0x00031eab). No game data, private
shaders, capture, images or executables are committed.

Mips, remaining sampler/primitive/raster domains, resource-only submissions,
production Console Size budgets, game material census/native-bank admission,
other-platform GPU vertices and matched real-game Razor/image/hash/audio/FPS
remain open. The production GXM renderer gate, full milestone tests,
whole-branch review, PR and merge remain pending.
