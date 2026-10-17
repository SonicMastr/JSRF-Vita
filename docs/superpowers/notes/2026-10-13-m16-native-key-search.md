# Native 16-byte key interval search

The ordinary C++ helper `game::find_key_interval` replaces `0x000B3E10` in the
working branch. Its original is 113 instructions / 299 bytes, and calls only
itself and `0x0014C690`, already `math::round_float`. The interpolation caller at
`0x000B45F5` passes a table, float query and two index words, then consumes EAX.
Only the first dword of each 16-byte record is read; the remaining record fields
are not inferred here. The helper lives in `common/` and shares the motion row
list, without assigning an unverified class name.

The original forwards ECX only to recursive calls and never dereferences it.
Four stack words and every RET 16 are verified against the original machine
code. A STDCALL row omits the unused object value while retaining exact stack
cleanup and EAX result; it has an explicit read-only `footprints::nothing`.
The existing host entries preserve caller registers. No fifth argument or
fastcall register argument is introduced.

## Preserved behavior

The lower key stays double after signed FILD plus the live unsigned correction
at `0x001C4558`. Only the upper key is stored to float before comparison. Outer
bounds admit equality and reject unordered comparisons. The following record
is read before the upper-endpoint return, even in admitted singleton/reversed
ranges. Midpoints retain wrapped dword subtraction, double multiplication by
the live float at `0x001C4550`, separate double addition, one float store and
the existing ties-to-even conversion. Left recursion precedes right recursion;
the final right recursion reuses the host frame. Unaligned reads, guest address
and index wrapping, constant aliases and exceptional values remain supported.

Readable addresses and terminating calls are required as for the original.
Aliases into its live callee stack, arbitrary nonterminating input and unmasked
FP traps are outside the established contract. M13/M14's existing x87 sticky
flags and host-stack residue policy remain unchanged.

## Validation and pending gates

The worker records failing stub tests and a negative lower-key float-rounding
control. Its final independent oracle compares 10,774 calls per platform on
MSVC x86/x64, Clang and GCC sanitizers. MSVC x86 also runs relocated original
machine code, verifying registers, stack and four-word calling convention.
Public integration tests use non-zero-base `GuestMemory`; the targeted x86
suite passes 14 cases / 103,803 assertions including shared-row shape/counts
and read-only footprint. Portable GCC/Clang tests and ARM compilation pass
warning-free; AArch64 is skipped without an installed compiler.

Actual Windows JSRF reaches **72,785 every-call original/native comparisons**,
matches the pristine deterministic hash log and exits zero. This is a quick
original-code check, not Vita performance evidence. Private evidence is in
`Desktop/jsrf-razor/JSRF-native-key-search-hybrid-v1-20261013` and the private
worker folder. The Vita original/control timing probe and actual-game own-symbol
CPU/GPU qualification are pending. No local speedup, FPS gain, release adoption
or stable-60 claim is made.
