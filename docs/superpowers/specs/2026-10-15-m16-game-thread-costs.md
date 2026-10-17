# M16: distinguish game-thread function costs

The latest PC capture ranks store32, native bridges and indirect dispatch using
process-wide samples; it cannot establish which thread or parent owns them.
The native PFT export already associates each FunctionRecord with a Thread.
Preserve that identity in the analyzer rather than presenting process aggregates
as the game thread. Keep the existing aggregate output compatible, add per-thread
function totals with native thread ID and ProcessThreadId, and retain unresolved
record counts and all loader/coverage warnings. Duplicate thread names must remain
separate; other processes must stay excluded. Do not sum inclusive child costs.

Test two same-name application threads, native tick conversion, foreign-process
exclusion and unresolved records before implementing. Run focused Razor tests and
analyze the existing real PFT fixture read-only. Acquire a fresh max-buffer actual
JSRF PFT after the newly fixed shader miss, with matching SELF/ELF, then inspect
its game-thread functions and retained caller contexts. Lost graphs qualify all
conclusions; no native rewrite or performance improvement follows from names alone.
No runtime budget, shader, fallback or graphics API change belongs to this work.
