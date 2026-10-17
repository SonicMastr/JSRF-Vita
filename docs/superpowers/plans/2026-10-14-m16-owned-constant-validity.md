# M16 owned constant validity implementation

Execute inline under the user's standing authorization to optimize and test
JSRF autonomously. Design: ../specs/2026-10-14-m16-owned-constant-validity-design.md.

1. Write and observe failing register/snapshot tests for exact bit predicates,
   ownership and binding subsets; implement the private-mutation register bank.
2. Add the immutable snapshot property and bank overload; replace admission's
   repeated constant loop. Preserve the raw-array API and all original reasons.
3. Route the D3D setter and viewport writes through the bank; update const CPU
   reads and meaningful state tests. Validate copy/reset and shader switches.
4. Run targeted project tests and original-helper parity, then warning-free Vita
   build. Freeze exact candidate binaries/sources outside Git.
5. Run actual JSRF through TMServer/host0 and maximum-buffer Razor CPU workflows.
   Include producer and renderer work in comparison. Record outcome, limits and
   trace paths in the optimization guide; reject an actual regression.

No milestone completion, merge or FPS claim follows from a standalone test.

Execution255/256: implementation, targeted tests, host complete-helper/factory
qualification, warning-free Vita builds and both actual JSRF CPU runs complete.
The original control removes component251 observers and matches configuration.
Observed admission81.193->75.501ms; execute188.138->182.276ms; producer mean
+0.749us/call. Candidate retained for further trials, not fully adopted or
milestone-complete. Exact populations, numeric/image limits and reproduction:
../notes/2026-10-14-m16-owned-constant-validity.md.
