# M16 exact constant-query experiment261

The full admission investigation identifies 671,888 repeated lane unions within
individual proofs, 44.36% of 1,514,832 observed lane unions. Another 170,368 repeat
between proofs and are outside this experiment. These are operation counts,
not a frame-time prediction. Existing block-summary, proof-certificate and
whole-draw caches do not establish the cost of exact-query reuse.

Keep large accepted geometry on the GPU: actual experiment260 rejects blanket
CPU lowering. Test removal of repeated ordered constant folds while retaining
the current interval arithmetic, input scanner and complete fallback.

Use eight bounded, direct-mapped entries local to one proof invocation. Keys
are the full signed raw lower/upper constant addresses. Values are exact ordered
four-lane unions, including the existing out-of-bank zero fold, before swizzle
and negation. Compare both keys on every hit. Singleton queries bypass the
cache. No values, verdicts or guest pointers persist between proofs.

The private renderer helper calls the candidate only after its existing owned
constant-validity gate and table construction. The original public xshader
helper, including the guest-side shader-construction caller, remains unchanged.
Do not expose arbitrary-range cache reuse as a public optimization without
qualifying exceptional endpoint behavior or adding an integer reuse-safety gate.

DEFAULT applies: decisions, first reasons, source bytes, every non-NZCV FPSCR
bit and errno match the original proof. Only the existing renderer proof-vs-proof
NZCV exception applies. No production FPSCR writes, synthetic effects, altered
math flags, new threads, GXM wrappers or increased memory/stack/pacing budgets.

One private executable provides original/candidate/qualification modes, selected
at startup. Qualification seeds and restores state in a separate test-only
translation unit, compares actual JSRF proof inputs under 32 rounding/FZ/DN/sticky
seeds, and records inputs and raw outgoing states. Performance modes perform no
state writes. Compare actual complete renderer/admission costs using retained
max-buffer CPU traces; an isolated host gain cannot establish adoption or FPS.
Preserve matching executables, symbols, sources, raw traces and restoration
evidence under Desktop/jsrf-razor. Keep the stable60 objective open.
