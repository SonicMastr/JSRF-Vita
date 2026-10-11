# Owned CPU point-size output

The scalar and batched NV2A interpreters retain oPts in their internal output
register files, but ordinary VertexOut omits it. This caused the owned CPU
fallback to discard the point size needed to reference native PSIZE rendering.
The first ownership test failed with zero retained sizes for 35 source vertices.

Opt-in scalar and batch exports now return raw oPts.x while executing the
program once. They preserve the entry value zero, every output mask, the
MAC/ILU output mux, END, signed zero and exceptional values under the existing
M3b facts section 3/4 rules. Reused batch workspaces cannot supply stale point
values when a program leaves x untouched or never writes oPts.

NativeVertexFallback retains these sizes in a reusable owned vector indexed
by source vertex. Indexed draws keep their original first/count and index
bytes, independently of the point buffer's order. Ordinary VertexOut stays
116 bytes; its scalar, batch and AOT call signatures remain unchanged. Point
fallback uses the batched interpreter once because the legacy AOT output ABI
cannot carry oPts. Other primitives retain the existing AOT path. Reuse and
rejection clear the point buffer, including alias rejection without modifying
the source arena.

## Verification

- Windows x86 and x64, Linux GCC and Clang: 120 selected shader, payload and
  GXM diagnostic cases / 1,805,036 assertions pass on each build.
- The portable check passes GCC, Clang and FMA-enabled host tests and compiles
  ARMv7 with VitaSDK. AArch64 is explicitly skipped because its compiler is
  absent.
- Normal GXM smoke and native Vita host builds pass without warnings.
- The public-header identity change requires refreshing the mutable private
  vertex bank. All three compiled vertex programs and matching SDBs are reused
  after current-emitter source verification; frozen line artifacts are intact.

These are CPU preservation and build checks. GXM still rejects points. Fixed
PSIZE entries, bounded packing, raw-size admission and normal/Razor devkit
native/fallback raster parity remain open. No point device test or game FPS
improvement is claimed by this preparation.
