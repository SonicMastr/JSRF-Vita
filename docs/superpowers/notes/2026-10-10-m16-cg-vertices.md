# M16 native Cg vertex lowering

## Shared instruction emission

`xshader::build_cg_vertex` lowers the decoded Program directly to native Cg.
GLSL ES and Cg share source reads, masks, dual-issue ordering, ARL, bounded
relative constants, r12, destination suppression and every MAC/ILU helper.
The emitter changes vector syntax/declarations, not instruction semantics.
Fixed helper templates substitute the vector type at emission; generated
GLSL is not parsed or passed through vitaGL. Shared public GPU binding/result
types retain the existing GLSL aliases and defaults.

SDK Graphics guide sections 5.1/5.2 distinguish entry attributes from global
uniforms. Therefore the Cg function receives used float4 inputs as explicit
arguments after its output arguments. Constants remain compact named global
uniforms, or the complete 192-vector array for relative reads. The backend
must append main, stream/output semantics and target conversion. A compiler
may strip unused bindings; native patching must inspect actual reflection
instead of assuming declaration-order hardware register indices.

The default GLSL source is byte-identical before/after this refactor for
the four ordinary MOV/DPH/DST/ARL fixtures. Concatenated SHA-256 remains
`bf71014119343dfdbf2fa4509daf267c7eb764428be5d85e445eb2dcf4e5415e`.
The first Cg unit test failed on its implementation stub, then passed after
the shared backend was added. Missing inputs, auxiliary results, relative
array admission, common bindings and malformed/no-END clearing are covered.

## Offline compilation

The installed SDK psp2cgc compiled 124 distinct private XBE census programs
without lowering or compiler rejection. These wrappers keep all NV2A outputs
observable. Their compile success is not game execution, full numeric
qualification or a production shader bank. Private game-derived sources,
GXP and SDB files stay outside the repository.

81 synthetic vertex programs and one fragment program compile separately.
The profile is `sce_vp_psp2` / `sce_fp_psp2`, with `-O1 -nofastmath
-bestprecision -nofastint -Werror`. Source, GXP, SDB and compiler identities
are recorded. All 206 final source/binary/symbol triples were verified,
including the private census. The default game's native GXM shader setting
remains empty; no new production renderer is enabled.

The SDK symbol tool confirms relative programs expose the complete
`nv_constants float4[192]` default uniform buffer. Runtime uploads use
sceGxmSetUniformDataF, including all 768 components for that array, rather
than assuming float-vector array offsets or a reported GL uniform limit.

## Actual native GXM device proof

A frozen host0 probe runs in Console Size mode 0. It links GXM/kernel only:
no vitaGL, runtime shader compiler, game code or display queue. Each fixture
is registered, reflected, patched and drawn to a 64x64 GXM target. The
fragment receives the selected result encoded as color and compares against
the CPU reference with the unchanged 2/255 bound. Raw auxiliary outputs use
test-local CPU register aliases described in the intermediate-domain note.

The first 71-program probe has zero pixel error. It covers MAC NOP through
ARL, all ILU operations, all 15 masks for points/back colors, paired MAC/ILU
destination rules, old-source paired ARL, relative in/out-of-range reads,
r12 aliasing and undeclared zero inputs. This tests chosen finite domains;
it does not qualify every exceptional arithmetic input.

The final 81-program probe adds native F32 component counts 1/2/3/4 and U8N
unpacking, first in compact aligned records and then with one-byte input
offsets and odd 21/25/29/33-byte record strides (21 for packed bytes). Actual
GXM padding matches NV2A FLOATn (0,0,0,1), and U8N matches bytes/255 within
1/255 after color encoding. No CPU expansion of these raw attribute records
occurs. Position/input records are filled with memcpy, not unaligned host
float accesses. This avoids assuming desktop GL layout behavior applies to
GXM. SDK guide section 4.4 supplies the typed-unpack contract; installed SDK
headers and actual reflection supply formats/resource indices.

After vertex completion, the probe poisons mapped vertex and index bytes
before waiting for fragments. Every reference pixel still passes. Final
maximum error is 1/255 across 81 actual GXP programs. All three kernel memory
totals exactly restore after teardown: user 252,706,816 bytes, CDRAM
117,440,512 bytes, contiguous 27,262,976 bytes. This synthetic context has no
guest block, so its free memory is not a native-game budget qualification.

Frozen final v3 SELF SHA-256:
`193957cc7fdeaf24053648b0e4550f676f119aba3fe991f78de2698fa8de33c2`;
matching ELF:
`c75f141db3b451f4ac7365193763ae994ea17c4f60dd2e6c2a1c61f2c59e4252`.
Private evidence is `vertex-cg-native-frozen-v3`, source snapshots, bank
identity and `vertex-cg-native-device-console-v3.log` under the M16 profile
folder. Earlier v1/v2 frozen binaries, sources and logs remain preserved.

Windows x86/x64 each pass 39 selected cases / 3,699 assertions, including
the unchanged actual GLSL GPU/fallback tests. Linux GCC/Clang each pass
39 selected cases / 317 assertions with explicit headless skips. Portable
GCC/Clang/FMA tests pass and ARMv7 compiles; AArch64 remains unavailable.
Normal/Razor native host builds pass. These checks retain prior GPU behavior
while adding the native source backend; they do not exercise a GXM game bank.

## Limits and integration next

The pure function emitter and [native diagnostic RHI submission](2026-10-10-m16-gxm-vertices.md)
are implemented. The diagnostic API matches a supplied private offline bank,
patches bounded compact layouts, applies RHI target/texture-coordinate scales
and retains counted owned numeric fallback and stage-specific retirement.
Production bank packaging remains pending; the game does not yet submit its
NV2A draws through a native GXM renderer. Qualify complete state/target/combiners, native-game budgets and matched
Razor/image/hash/audio/FPS windows. No new game FPS gain or fresh production
Razor evidence is claimed by these synthetic shader/unpack tests.
