# M16: GPU vertex cost and bounded NV2A arithmetic

The Vita frame is GPU-bound. The GPU295 Razor PMON trace of the GLES2
renderer shows about 49 ms of vertex (TA) work per main-scene frame, with the
vertex pipe about 84% busy, overlapped with about 55 ms of fragment work. This
note records why the NV2A vertex programs cost so much and the opt-in bounded
lowering that removes most of the cost (spec M16-D3a). Private evidence (the
29 captured draws, generated sources, GXPs and compile logs) stays in the M16
profiling temporary folder; no game data is committed.

## The strict lowering

`libs/xshader/src/glsl_vertex.cpp` lowers each decoded instruction into GLSL
(and native Cg for the GXM bank). Every source is snapshotted before the
writes (dual issue), lanes are written by mask, r12 is oPos, and every MAC
product and sum goes through a helper that keeps an NV2A rule (facts note
section 4) whatever the data:

| Helper | Rule | Why a helper |
|---|---|---|
| `nv_mul(a, b)` | `0 * anything = +0`, inf and NaN included | IEEE gives NaN for `0 * inf` and `-0` for signed zeros |
| `nv_add(a, b)` | left NaN first, then right; opposite infinities give an uploaded NaN (`nv_special.x`) | ES compilers may fold `x + -x` to 0 |
| `nv_rcp`, `nv_rcc`, `nv_rsq` | `1/0 = +/-inf` by sign; RCC clamps away from 0 and inf; RSQ uses `abs` | ES division by zero need not give infinity |
| `nv_exp`, `nv_log`, `nv_lit` | M16 vertex-op contracts | special values and exact LOG decomposition |
| `nv_colour4` | NaN becomes 1, then clamp to [0, 1] | output rule for oD0/oD1/oB0/oB1 |
| `nv_constant_at` | relative reads outside c[-96..95] read zero, with a clamped load | GLSL out-of-bounds reads are undefined |
| ARL | floor, NaN to -1000, clamp to +/-1000 before the int conversion | int conversion of NaN or huge values is undefined |
| DP3/DP4/DPH | left-to-right `nv_add(nv_dot, nv_mul(...))`, never `dot()` | GLSL `dot` has unspecified grouping |

The tail in `libs/rhi/src/gles2/programs.cpp` (`nv_window_w`, 1/16 snapping,
target conversion) is shared by both lowerings and unchanged.

## Program identity, cache keys and compile options

- `rhi::VertexProgramSnapshot` lowers once per vertex shader at creation
  (`xd3d8` `D3DDevice_CreateVertexShader`), with all 192 constants bound as a
  relative array.
- `gles2::Programs::vertex` keys a pair on the snapshot pointer plus layout,
  combiner/stage key and point flag, then deduplicates by exact vertex source.
  With bounded arithmetic the selected lowering's `arithmetic` joins the key.
- The Vita persistent cache keys on the full source (with the layout comment)
  and `vita_shader_compiler_identity()`.
- Compile options live in `libs/rhi/src/gles2/vita_compiler.h`
  (`SHARK_OPT_SAFE` = O1, fast-math on, fast-precision off, fast-int on) and
  `context_vita.cpp` `shader_compiler_stage`, which turns fast-math off for
  strict NV2A vertex stages. This work did not change them.

## The game's programs and data

The 29 captured live draws (18 distinct lowerings) contain 784 instructions:
DP4 300, DP3 142, MUL 121, MAD 98, ARL 42, ADD 41, MOV 25, SGE 6, MIN 3,
MAX 2, SLT 2; ILU MOV 67, RCC 29, RSQ 4. 282 instructions read relative
constants (skinning). This matches the facts-note census (no DPH, DST, RCP,
EXP, LOG or LIT).

Their bindings are all finite. Bound constants peak below 2^24 (the D24 depth
scale 16777215 in c[-38].z) and attributes below 2^6; one bound but unused
relative-array slot holds a subnormal. With finite bindings the only
operation in these programs that can make an infinity is RSQ of zero
(normalizing a zero vector), where the NV2A then needs `0 * inf = 0`. RCC is
finite for every non-NaN operand.

## Offline cost

Measured with the SDK's `psp2cgc` (`-profile sce_vp_psp2 -nofastmath`, the
runtime vertex profile without fast-math) on the generated GLSL wrapped in
vitaGL's Cg prelude and the production tail, then `psp2shaderperf`. The
instruction count is the GXP header's primary-program word count (offset
0x3C), summed over the 18 distinct programs:

| Lowering | O1 | O3 |
|---|---|---|
| Strict (production) | 55,809 | 38,028 |
| Bounded | 16,648 | 9,116 |
| Bounded without the product select (not exact, for reference) | 8,820 | 6,518 |

So the lowering alone gives 3.4x at O1 and 4.2x at O3; with O3 as well,
6.1x against today's strict O1. The last row shows what the product select
costs (1.9x at O1, 1.4x at O3): without it psp2cgc forms 426 `dot.f32` at
O1, whose rounding is not qualified (below). `psp2shaderperf` hangs on every strict
program (more than 60 s; its path analysis meets nv_add's four branches per
operation), so its cycle estimates exist only for bounded programs: for
example the 30-instruction skinned program estimates 889 cycles at O1 and
474 at O3, and the 12-instruction title program 343 and 164.

O3 against O1 on the same source is mostly boolean materialization: at O1
every compare that feeds a select becomes `cmp`, `add.fx8`, `or.u32`,
`cmp.ne.u8` and a predicated move; O3 emits one `cmov`. The earlier
"758-857 integer ops at O1, 159-182 at O3" figures (v180-era sources, where
nv_add had no branches) are this effect, not the lowering: the retained v180
sample compiles to 900 ALU / 529 integer ops at O1 and 442 / 117 at O3 from
identical source.

## Compiler contraction facts

Small probes with `psp2cgc`:

- `x + 0.0` is folded away even with `-nofastmath -bestprecision`.
- A sequential `s = a.x*b.x; s += a.y*b.y; ...` becomes one `dot.f32` at O1
  and O3, even with `-bestprecision`.
- `a*b + c` becomes one `mad.f32` at O3 (O1 keeps `mul` then an add).

Whether `dot.f32` and `mad.f32` round like the separately rounded reference
is a hardware question no device run has answered. The strict lowering is
safe because every product is a select's output (`nv_mul`), which the
compiler cannot fuse into an add or a dot. The bounded lowering keeps exactly
that barrier: each product is `nv_mulf`, a product followed by a zero-result
select (one `cmov.eqzero` at O3). The compiled bounded programs contain no
`dot.f32` and no fused `mad.f32` in the NV2A body; the three fused `mad.f32`
at O3 are in the shared clip-space tail.

## The bounded lowering

`xshader::VertexArithmetic::Bounded` tracks, for every register lane, what
bounded bindings prove: Finite with `|x| <= 2^e`, NoNaN (finite or an
infinity), or Any. Inputs and constants, relative reads included, start
Finite(24); temps and oPos start Finite(0). Bounds follow the operations
(`2^(ea+eb)` for a product, `2^(max+1)` for a sum, `+2` for a dot of at most
four terms); a bound above 2^127 becomes NoNaN, because `|x| <= 2^127` cannot
round to infinity. RCC gives Finite(64), RCP and RSQ NoNaN, EXP/LOG/LIT Any.

- A product of Finite operands is `nv_mulf(a, b)`: IEEE product, then `+0` for
  a zero result. With no infinite or NaN operand this equals `nv_mul` except
  for the sign of a nonzero product that underflows to zero, a domain where
  the GPU's flush-to-zero already departs from the float32 reference.
- A sum with at least one Finite operand is a native `+`: the result is NaN
  only from a NaN operand (same NaN class as `nv_add`; the NaN payload is not
  observable in any output rule), and no opposite infinities can meet.
- Everything else keeps `nv_mul`/`nv_add`, so zero-vector normalization still
  gives zero.
- Only lanes some destination reads are computed.
- NaN-free colours use `clamp(x, 0.0, 1.0)` instead of `nv_colour4`.
- ARL of a NaN-free operand is `clamp(floor(x), -1000, 1000)` into a float
  a0; relative reads use `nv_constant_bounded`, a clamped load and a select.
  Both remove the per-read branches psp2cgc makes from the integer selects.

In the captured programs 11 of the 18 distinct lowerings have no strict
operation left; seven lighting/blending programs keep 3 to 62 of up to 267
(RSQ results, and chains whose 2^24 bound compounds past 2^127: the tail's
oPos * RCC or a long two-bone blend).

## Selecting the program

`JSRF_FAST_VERTEX_LOWERING` (CMake, first named `JSRF_GLES2_FAST_VERTEX_LOWERING`;
ON by default for the Vita build and OFF on the desktop presets since
2026-10-17, see [the default switch](2026-10-17-fvl-default.md);
`scripts/vita_build.sh` reads the same environment variable) makes xd3d8 build the bounded lowering
next to the strict one. A draw selects it only when:

- every float attribute lane the layout reads passes
  `xshader::vertex_value_bounded` (finite, `|x| <= 2^24`):
  `rhi::vertex_attributes_bounded` scans the bytes xd3d8 appends, one
  branch-free pass over count x float lanes (normalized bytes are skipped).
  A compacted indexed draw (`IndexedVertices`) scans exactly the vertices
  its gather copies, through `order()`; until 2026-10-17 it scanned the first
  `count()` vertices of the index range instead, so a used vertex past that
  prefix was never checked. No PC run reached that case: the attract demo
  to frame 8700, fast-route213 for 900 s and the new, load and save game
  routes for 600 s each selected the same program either way;
- every bound constant passes the same check, folded into the copy
  `VertexDrawData` already makes (at most 192 rows).

Otherwise the draw uses the strict program, which is also what every draw
uses with the option OFF. The attribute scan is the only new per-draw CPU
cost: about three instructions per float lane, roughly 0.2 to 0.5 ms per
frame on the Cortex-A9 for 30k vertices with 8 float lanes (an estimate, not
measured on the device).

## Tests

- `tests/xshader/test_glsl_vertex.cpp`: selection of native and strict forms,
  overflow tracking, strict source unchanged, colours, ARL and relative reads.
  The strict lowering of all 29 captured programs is byte-identical to the
  pre-change emitter.
- `tests/rhi/test_glsl_vertex_gpu.cpp` exact mode: the shader compares the
  output with `run()`'s value uploaded as a uniform. Strict and bounded
  MUL/ADD/MAD/DP3/DPH/DP4/DST, colours, a transform chain and relative reads
  (in and out of range) match bit for bit over 24 random finite data sets
  each on the desktop GPU; a 1-ulp change to `nv_mulf` fails 508 of 4,340
  assertions. Zero-vector RSQ and injected infinities/NaNs (which select the
  strict program) keep the zero rule.
- `tests/rhi/test_vertex_payload.cpp`: selection by bindings and the
  attribute scan, of a compacted draw's listed vertices too.
- `tests/xd3d8/test_vertex_program.cpp`: a compacted draw whose used vertex
  past the prefix holds a NaN or 2^25 takes the strict program, and an
  unused vertex's infinity does not matter.

All 58 generated captured-program sources (strict and bounded, with the
tail) pass `glslangValidator` as GLSL ES 1.00 vertex shaders.

## Device qualification (pending)

1. Run the exact-mode GPU cases on the Vita with the production strict
   vertex profile (O1, fast-math off), plus the RCC signed-zero case, to
   confirm the hardware's separately rounded `mul`/`add`, `cmov` and the
   bounded relative read.
2. Build with `JSRF_GLES2_FAST_VERTEX_LOWERING=ON`, run the null-hash and
   default-override GLES2 routes and compare frame hashes and probe images
   with an OFF build (they must match; any difference is a bug).
3. Capture a GPU Razor PMON trace of the same garage scene with ON and OFF
   and compare the vertex (TA) time; record the attribute-scan cost in the
   CPU capture.
4. Only then consider turning the option on by default, and separately
   whether the vertex profile should move to O3.
5. Optional: an exact device test of `dot.f32` and `mad.f32` against
   separately rounded products and sums (random mantissas, cancellation). If
   the hardware rounds them as the reference does, the product select could
   go, for a further 1.4x to 1.9x.

## Device runs of 2026-10-17

Production O3 seed build against the same build with `JSRF_GLES2_FAST_VERTEX_LOWERING=ON` (FVL), fast_route213
(`tests/integration/inputs/fast_route213.txt`), DevKit Size, medians of the 30-frame FPS lines:

| Window (frames) | control (3 runs) | FVL (2 runs) |
|---|---:|---:|
| intro 121-1111 | 59.4-59.9 | 59.7 |
| heavy scene 1171-1441 | 9.82-9.85 | 7.93-7.94 |
| garage 1531-1621 | 25.7-25.8 | 28.1-28.5 |
| gameplay 1681-2941 | 34.98-35.00 | 38.23-38.32 |

- **Pair budget.** With FVL the attract demo (`none.txt`) filled the shared 32-pair table (28 bounded, 4 strict) and
  failed at 239 s ("vertex pair budget reached"; on the PC at 70 s). Bounded pairs now have their own bound of 32
  (`kMaxBoundedVertexVariants`, spec M16-D3a), and a bounded draw whose pair cannot be admitted draws with its strict
  pair. After the fix the attract demo ran 600 s with no error and no shader-cache miss.
- **Pixels.** Deterministic `host0:` probes of the O3 control and FVL builds were byte-identical on fast_route213 (119
  of 119 frames every 50, 161 of 161 dense). On the attract demo 119 of 120 frames were identical; in one run frame
  8500 lost a fixed-function draw (an alpha-tested DXT1 building, draw 26 of 180) under FVL. Repeat runs of both
  builds were byte-identical to control at frames 8400-8600, the PC never reproduces it (123 of 123 frames identical,
  OFF against FVL), and FVL's arithmetic cannot touch a fixed-function draw: it is an open one-off of the device path
  (that run followed long runs without a reboot), not an FVL property.
- **Compacted draws.** For a compacted indexed draw the bounded gate scanned the first `compact.count()` vertices of
  the index range rather than the vertices `gather` copies; it now scans through `order()`. It never changed a
  selection on the measured routes.
- **Open.** FVL is slower in the heavy scene; the leading hypothesis is the per-draw attribute scan on the game thread.
  FVL stays off by default until that is measured and resolved.
