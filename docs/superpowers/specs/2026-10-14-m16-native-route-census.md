# M16: complete native-route cost census260

Question: across the actual JSRF draw population, which categories cost less
to execute through existing native CPU lowering than to admit and execute on
the GPU? Historical proof costs cannot answer this because CPU conversion,
expanded output uploads and common rendering can change the result.

Use one private executable and two exact serving-root file modes. Mode0 keeps
the current public255 GPU-admission path. Mode1 sends validated owned non-point,
non-auxiliary NV2A draws with existing full-match native kernels through the
unchanged complete CPU lowerer. Unsupported/null-kernel/point draws retain the
existing route. The immutable snapshot factory's full-program kernel contract
remains binding. Do not introduce a per-vertex kernel lookup or a shader hash
as a correctness guard. Both modes preserve the existing CPU lowerer, pixel
programs, VitaGL calls, targets, order and frame/resource lifetimes.

This is a bounded performance experiment, not numerical qualification or a
production policy. No proof-only numerical exception extends to this route.
Observe complete caller status/errno without masking, setters or replay.
Existing fallback behavior is not evidence of GPU-route equivalence. Failed
lowering follows the existing error path; no late proof replay is allowed.

Record complete draw and nested admission, lookup, CPU execution, uniform,
upload and submission scopes. In frames1321..1328 aggregate by full immutable
microcode, input/constant maps, physical layout and primitive. Retain complete
code/layout descriptors outside Git, per-frame calls/vertices/bytes, route and
failure counts, and bounded raw caller-state samples. Counter/table overflow,
clock regression, missing groups or incomplete frames invalidate accounting.
Do not add nested costs to their enclosing draw, add independent medians,
mix historical251 and current260 timings, or extrapolate FPS.

Build warning-free through the existing Vita helper with unchanged compiler,
driver, shader payloads, numerical flags, clocks and memory/queue budgets.
Freeze ELF/SELF, sources, identities and build output before running. Use the
same existing warm snapshot/input/options and max-buffer CPU capture workflows
in both actual JSRF runs. Keep every trace with its own symbols in Desktop's
`jsrf-razor` folder. Add an existing frame-probe request, not a GXM wrapper.
Preserve run/capture failures and restore saved device/serving-root state after
the owned process is absent. Inspect raw trace diagnostics before using timing.

The result must rank measured whole-category wins and regressions and show
their changed transfer costs. A5% gate does not veto a real CPU saving. Only a
separately qualified subset can later become a production route; this census
does not select a blanket vertex threshold, claim image equivalence, or satisfy
the stable60FPS objective by itself.
