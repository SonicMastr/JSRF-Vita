# M16: own constant validity with its values

This implements the standing optimization goal using measurement251. It is a
bounded change to constant ownership and admission, not a new renderer. Stable
60 FPS remains the overall target and is not established by this change.

## Problem and decision

Original admission spends a median 10.400 ms/frame classifying bound constants
in the measured title scene. Nineteen of twenty shader groups bind all 192 rows.
Every draw snapshot owns immutable values, yet every admission and small-draw
retry classifies them again. Current writes are confined to SetVertexShaderConstant
and the two viewport rows; read-only CPU execution also consumes the same bank.

Maintain the exact binding predicate with each host-owned constant register when
written, and copy the selected validity into the immutable VertexDrawData. The
consumer then reads a boolean. A raw-array snapshot constructor remains supported
and derives validity while copying its bound rows; the real D3D path uses the
incrementally maintained bank. No certificate membership scan is introduced.

The predicate matches native_vertices.cpp: magnitude bits are zero or at least
0x00800000, and no greater than 0x5E800000 (2^62). Both signed zeros pass;
subnormals, NaNs, infinities and larger magnitudes fail. Only integer operations
classify bits, independent of rounding/FZ/status. Unbound invalid rows do not
reject a sparse shader. A relative shader binds the whole bank as before.

## Ownership and interfaces

`rhi::VertexConstantRegisters` owns float[192][4], validity bits and an invalid
row count. Public reads expose only const rows or a const array reference. Its
checked write operation copies supplied bytes and updates only written rows.
There is no mutable raw alias. Default/copy/reset state includes both values and
validity. A state block owns this type; viewport updates use the same writer.

VertexDrawData owns its copied bound values and their supported flag. No alias to
the producer bank survives creation. Later bank writes, shader switches, bank
destruction and queued-frame recycling cannot change an older snapshot. Both
constructors preserve exceptional values for exact CPU fallback; creation does
not reject them. Existing metadata/layout checks and first-reason ordering stay
intact. Admission's constant predicate becomes this immutable property.

## Alternatives

Rechecking every snapshot at admission retains the measured repeated category.
Passing a caller-supplied trusted boolean permits stale metadata and is rejected.
A cross-frame cache adds identity/membership work and was already unsuccessful.
Narrowing shader constant reads could also remove false fallbacks, but requires
separate semantic proof; this change preserves the complete existing binding set.

## Verification and acceptance

Test first: exact predicate boundaries, all lanes/rows, sparse versus whole-bank
bindings, repair of invalid rows, copies, reset, bad writes and frozen snapshot
ownership. Use original complete admission as the numerical/reason/source oracle
on retained actual draws and existing edge fixtures. DEFAULT numeric contract
still applies; no FPSCR setter/masking, errno replay, gate bypass or constant
sanitizing is added. Keep all original range propagation and CPU fallback.

Build warning-free, run targeted project tests, and run actual JSRF with matching
Razor CPU evidence before adoption. Compare complete-frame CPU costs including
producer constant updates; moving work across cores alone is not a saving.
Measure the saved consumer checks and added writer work separately when possible.
Keep original binaries and traces. No clock/stack/heap/queue budget increase.

## Limits

10.400 ms is the current category, not a promised net saving. Writes may touch
many rows. This does not eliminate the 46.093 ms proof or 23.036 ms input-range
category, change GPU eligibility, or fix P0/P1/P2 false fallbacks. Larger
dependency/relative-set work continues separately from this bounded elimination.
