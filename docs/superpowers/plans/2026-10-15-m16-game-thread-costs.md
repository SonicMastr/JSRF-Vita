# M16: game-thread cost attribution

1. Add failing per-thread PFT tests with repeated thread names and unresolved data.
2. Preserve native ThreadId/ProcessThreadId in separate function aggregates and
   render the IDs in Markdown; retain existing process totals and limitations.
3. Run Razor tests and a read-only real-export check. No device rebuild needed.
4. Run actual JSRF with frozen288 and verified shader292; take max PC1000ms/PFT100ms
   after frame1501. Preserve all failures and close the owned run/configuration.
5. Package matching binaries, raw captures, per-thread report/caller analysis and
   source evidence. Choose the next native routine from observed caller work.
