# M16: exact missing shader capture

The shader-stall-identity note establishes an unknown CPU cache identity with
key39dfc85ebac35d3c. Preserve its exact driver/identity before compilation in a
private diagnostic build of the measured288 baseline. Intercept only that key
after a cache miss. Save complete byte strings to a separate diagnostic folder,
respect existing identity/driver bounds, reject existing output files, check
write/flush/close results, then return an explicit rendering error. A successful
capture is not a successful game run, shader compile or performance trial.

Test byte preservation, embedded NULs, nonselected keys, existing records,
missing directories and size rejection before implementation. Build through the
Vita script; preserve exact source/SELF/ELF identity. Run actual JSRF via host0,
retrieve the diagnostic files after application exit, verify their exact key,
extract source/profile/bindings, and use the existing pinned host translator,
installed compiler, reflection/association and framing checks. No renamed donor
records or guessed input, CPU vertex fallback, GXM intervention, budget/clock
increase, compiler deadline extension or download. Stage the verified seed with
the app absent and prove cache hit/progress in actual JSRF before calling it fixed.
