# Experiment285 execution

1. Record current generic bridge behavior in independent whole-state tests:
   cdecl/stdcall/fastcall/thiscall, void/scalar/pointer/float/double/wide results,
   unaligned stacks, nested callbacks and write-hook/base changes.
2. Implement a private function/convention template preserving M14-D10 exactly.
   Test against the real current overrides.cpp, not a copied expected model.
3. Generate the private entry table from the existing override lists. Keep byte
   and RET checks in boot, registration ownership and selected replacement rows.
4. Build actual JSRF with the same driver, shaders, GPU-only route and collision
   candidate as283. Freeze the matching SELF/ELF and all changed/private inputs.
5. Run on the devkit via host0, collect max-buffer CPU capture, verify no CPU
   vertex fallbacks, inspect a title probe, restore options/HUD and close the run.
6. Compare complete frame/render scopes and workload counts, code size and named
   samples. Report uncertainty and reject regressions. Preserve CPU/GPU capture
   workflows and user-readable evidence under Desktop/jsrf-razor.

Main executes inline; the independent frame-validation audit has a disjoint
report-only scope. Adoption/full milestone review and merge remain separate.
