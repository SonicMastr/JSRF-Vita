# M29d Draw Path Waste Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or
> superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Remove the eight certain wastes the CPU capture g1 found on the game thread's draw path (findings C1 to C8,
about 1.2 ms a drawn frame together) without changing the picture or the game's results.

**Architecture:** Jet2's clone is never modified: its host files change only in the build's shadow copy, through the
anchored edit lists of `jet2/port/device/device_patches.py`. Logic that can be tested lives in headers of
`jet2/port/device/`, which the patched `host/device.cpp` includes through `hooks.h`; the edits themselves are checked
as text by `test_patched_device.py`.

**Tech Stack:** C++ (clang for the Vita build, host g++ for the PC tests, doctest), ARM NEON intrinsics, Python 3
patch lists and tests, WSL.

**Spec:** `docs/superpowers/notes/2026-12-23-m29-cpu-capture-g1.md` (section 3)

## Global Constraints

- Jet2 (`C:\Users\jaylo\jsrf-ref\Jet2`) is never modified. It has no licence file: nothing of it is copied into our repository beyond the short anchor texts an edit needs. Its sources change only in our build's shadow copy, through the anchored edit lists; an anchor is the shortest text that occurs exactly as often as the edit says.
- Never commit game data, generated shader sources, a shader bank, a screenshot, a log or a build output.
- Every fix here is exact: the picture, the sound and the game's results do not change. A change that is not exact is not part of this plan. If a step's exactness argument does not hold in the code you read, stop that task and report it; do not "fix" it another way.
- Code is readable: descriptive names, small functions, a comment for anything not obvious that says what and why and cites its source. Follow the style of the file being changed. LF line endings. Builds and tests are warning-free (`-Wall -Wextra -Werror`).
- Commits: one logical change each; `git -c user.email="jaylon@kobo.io" -c diff.ignoreSubmodules=all commit`; never `git add -A`; the message ends with `Co-Authored-By: Claude Sonnet 5.6 <noreply@anthropic.com>`. Never `git stash`.
- Only the main session uses the devkit and runs the full Vita build (`scripts/jet2_port_build.sh`). WSL: one heavy build at a time, at most 8 jobs for an agent.
- No install, no download, no advisor, no subagents.
- All paths below are relative to your worktree (in WSL under `/mnt/c/Users/jaylo/jsrf-wt/<worktree>`). Commands that start with `wsl` are PowerShell; the `git` blocks are Git Bash.

---

## File structure

| File | Change | What it is for |
|---|---|---|
| `jet2/port/device/compare.h` | modify | Task 1: the NEON compare and its self-check |
| `jet2/port/device/hooks.cpp` | modify | Task 1: runs the self-check once at start and logs its answer |
| `jet2/port/tests/device_cost/test_draw_path.cpp` | modify | Task 1: tests of both forms and of the self-check |
| `jet2/port/device/verify.h` | modify | Task 2: an empty demoted set answers without a probe |
| `jet2/port/device/draw_math.h` | create | Task 5: `ceil_to_int`, the scissor's rounding without libm |
| `jet2/port/device/hooks.h` | modify | Task 5: includes `draw_math.h` into `host/device.cpp` |
| `jet2/port/tests/device_cost/test_draw_math.cpp` | create | Task 5: its test |
| `jet2/port/device/device_patches.py` | modify | Tasks 3 to 7: the edits of Jet2's `host/device.cpp`, `shaders.cpp` and `window.cpp` |
| `jet2/port/device/check_patches.py` | modify | Task 7: also writes the patched `window.cpp` |
| `jet2/port/tests/device_cost/test_patched_device.py` | modify | Tasks 3 to 7: reads the patched copies |

Tasks are independent of each other; do them in order, one commit each.

**How the edits are organised.** `device_patches.py` gets one new list, `PER_DRAW`, placed after `ADDRESS_CHECK` and
joined into `HOST_EDITS` before `AFTER_GXM`:

```python
HOST_EDITS = TEXTURES + MEMO + GEOMETRY + COUNTERS + DRAW_PATH + PLACEMENT + ADDRESS_CHECK + PER_DRAW + AFTER_GXM
```

Its header comment:

```python
# What a draw paid for and did not need (CPU capture g1, docs/superpowers/notes/2026-12-23-m29-cpu-capture-g1.md,
# findings C2 to C7): work made again from inputs that did not change, and debug paths nothing has switched on.
PER_DRAW = [
]
```

Every anchor below was checked against the clone at `837fa76` (`device_patches.JET2_COMMIT`). An edit's anchor must
match the original text, so that `check_patches.py` passes in all three orders it tries; none of these edits depends
on the GXM renderer's list.

**The checks every task ends with** (called "the device tests" below):

```powershell
wsl -e bash -lc "cd /mnt/c/Users/jaylo/jsrf-wt/<worktree> && bash jet2/port/tests/device_cost/run.sh"
```

Expected: doctest's `[doctest] Status: SUCCESS!`, then `check_patches.py`'s line with no error, then `OK` from
`test_patched_device.py`.

**The syntax check** (Tasks 3 to 7, in place of the full build): write the patched host files with
`python3 jet2/port/device/check_patches.py --jet2 /mnt/c/Users/jaylo/jsrf-ref/Jet2 --out <a folder under your worktree's build/>`
and compile the file the task changed with `-fsyntax-only`, the host flags of `jet2/port/build/flags.py` (`-w`
replaced by `-Wall -Wextra`) and the include paths of the last build, read from `~/.cache/jet2-port` (write nothing
there). Do it before and after the task's edit: the warnings must be the same ones. Put both counts in the report.

---

### Task 1: The state compare in NEON intrinsics (finding C1)

**Why:** `words_differ` is the compare of every state block the device layer keeps (transforms, constants, the pixel
key, the pixel constants' inputs, the geometry key). Clang builds its four-word sum with one NEON-to-core move per
lane and spills: 75 instructions for 64 bytes, 155 for 256. 142,887 samples in the capture, 1.21 ms a drawn frame.
With intrinsics the sum stays in one NEON register and one move ends it.

**Exactness:** the function returns the same boolean for every input: it ORs the exclusive-or of the same bytes.
Unaligned loads are allowed (`vld1q_u8`). The byte tail is unchanged.

**Files:**
- Modify: `jet2/port/device/compare.h`
- Modify: `jet2/port/device/hooks.cpp` (the first-frame block of `frame_end`)
- Test: `jet2/port/tests/device_cost/test_draw_path.cpp`

**Interfaces:**
- Produces: `bool jet2::device::words_differ(const void *, const void *, size_t)` (unchanged signature),
  `bool jet2::device::words_differ_portable(const void *, const void *, size_t)`,
  `bool jet2::device::compare_self_check()`.

- [ ] **Step 1: Write the failing tests**

Add to `jet2/port/tests/device_cost/test_draw_path.cpp`, after the existing `words_differ` test case:

```cpp
TEST_CASE("the portable compare and the one in use agree on every block") {
    std::vector<uint8_t> a(300), b(300);
    uint32_t state = 12345;
    for (int round = 0; round < 2000; round++) {
        for (size_t i = 0; i < a.size(); i++) {
            state = state * 1664525u + 1013904223u;   // (a linear congruential step: any spread of bytes will do)
            a[i] = uint8_t(state >> 24);
            b[i] = (state & 0x700) ? a[i] : uint8_t(a[i] ^ 0x10);   // about one byte in eight differs
        }
        const size_t offset = state % 5, length = (state >> 8) % 257;
        CHECK(words_differ(a.data() + offset, b.data() + offset, length) ==
              words_differ_portable(a.data() + offset, b.data() + offset, length));
    }
}

TEST_CASE("the self-check of the compare passes") {
    CHECK(compare_self_check());
}
```

- [ ] **Step 2: Run them to see them fail**

Run the device tests. Expected: a compile error naming `words_differ_portable` and `compare_self_check`.

- [ ] **Step 3: Implement**

Replace the body of `jet2/port/device/compare.h` after its `#include` lines (keep the file's opening comment, and
add to it one sentence: on the Vita the sum is kept in a NEON register by intrinsics, see `words_differ`):

```cpp
#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif

namespace jet2::device {

// The portable form: what every other form must answer, and what the PC tests run.
inline bool words_differ_portable(const void * a, const void * b, size_t bytes) {
    const uint8_t * p = static_cast<const uint8_t *>(a);
    const uint8_t * q = static_cast<const uint8_t *>(b);
    uint32_t differences[4] = {};
    for (; bytes >= 16; bytes -= 16, p += 16, q += 16) {
        uint32_t x[4], y[4];
        memcpy(x, p, 16);
        memcpy(y, q, 16);
        for (int i = 0; i < 4; i++) differences[i] |= x[i] ^ y[i];
    }
    uint32_t rest = differences[0] | differences[1] | differences[2] | differences[3];
    for (; bytes; bytes--) rest |= uint32_t(*p++ ^ *q++);
    return rest != 0;
}

#if defined(__ARM_NEON)
// Sixteen bytes a turn: exclusive-or, OR into a sum that stays in one NEON register, and a single move to a core
// register at the end. Written with intrinsics because clang built the portable form's four-word sum with a move per
// lane and spills between the turns (CPU capture g1, docs/superpowers/notes/2026-12-23-m29-cpu-capture-g1.md, C1:
// 75 instructions for 64 bytes). vld1q_u8 takes any alignment.
inline bool words_differ(const void * a, const void * b, size_t bytes) {
    const uint8_t * p = static_cast<const uint8_t *>(a);
    const uint8_t * q = static_cast<const uint8_t *>(b);
    uint8x16_t differences = vdupq_n_u8(0);
    for (; bytes >= 16; bytes -= 16, p += 16, q += 16)
        differences = vorrq_u8(differences, veorq_u8(vld1q_u8(p), vld1q_u8(q)));
    const uint32x4_t words = vreinterpretq_u32_u8(differences);
    const uint32x2_t halves = vorr_u32(vget_low_u32(words), vget_high_u32(words));
    uint32_t rest = vget_lane_u32(vpmax_u32(halves, halves), 0);   // the larger lane: zero only when both are
    for (; bytes; bytes--) rest |= uint32_t(*p++ ^ *q++);
    return rest != 0;
}
#else
inline bool words_differ(const void * a, const void * b, size_t bytes) { return words_differ_portable(a, b, bytes); }
#endif

// The form in use against the portable one: every length up to 80 bytes at four alignments, equal, with each single
// byte changed, and with a byte changed just past the end. The PC tests cannot run the NEON form, so the Vita runs
// this once at start (hooks.cpp) and logs the answer.
inline bool compare_self_check() {
    constexpr size_t LONGEST = 80, ALIGNMENTS = 4;
    uint8_t a[ALIGNMENTS + LONGEST + 1], b[sizeof a];
    for (size_t i = 0; i < sizeof a; i++) a[i] = b[i] = uint8_t(i * 37 + 11);
    for (size_t offset = 0; offset < ALIGNMENTS; offset++)
        for (size_t length = 0; length <= LONGEST; length++) {
            const uint8_t * x = a + offset;
            uint8_t * y = b + offset;
            if (words_differ(x, y, length) || words_differ_portable(x, y, length)) return false;
            for (size_t at = 0; at < length; at++) {
                y[at] ^= uint8_t(1u << (at % 8));
                const bool seen = words_differ(x, y, length) && words_differ_portable(x, y, length);
                y[at] ^= uint8_t(1u << (at % 8));
                if (!seen) return false;
            }
            y[length] ^= 0x80;   // not part of the block
            const bool leaked = words_differ(x, y, length);
            y[length] ^= 0x80;
            if (leaked) return false;
        }
    return true;
}

}  // namespace jet2::device
```

In `jet2/port/device/hooks.cpp`, in `frame_end`'s first-frame block, after `load_options();`:

```cpp
        // the NEON compare is reached by no PC test: checked here against the portable one, once (compare.h)
        HostLog(compare_self_check() ? "device: compare self-check passed"
                                     : "device: CRITICAL: the compare in use disagrees with the portable one");
```

- [ ] **Step 4: Run the device tests**

Expected: all three parts pass.

- [ ] **Step 5: Look at what the Vita compiler makes of it**

Write a scratch file under your worktree's `build/` that includes `compare.h` and has four `noinline` functions
calling `words_differ` with 32, 64 and 256 constant bytes and with a variable length. Compile it to assembly (`-S`)
with the compiler and the host flags of `jet2/port/build/flags.py`, once with this task's `compare.h` and once with
the file as it was (`git show HEAD:jet2/port/device/compare.h`). Put in the report, for each of the four functions,
the instruction count and the count of NEON-to-core moves (`vmov` with a core register operand) before and after.
Expected: fewer instructions in all four and at most three such moves in each. If the new form is not smaller, stop
and report; do not commit.

- [ ] **Step 6: Commit**

```bash
git add jet2/port/device/compare.h jet2/port/device/hooks.cpp jet2/port/tests/device_cost/test_draw_path.cpp
git -c user.email="jaylon@kobo.io" -c diff.ignoreSubmodules=all commit -m "$(cat <<'EOF'
jet2 port: the state compare keeps its sum in one NEON register

words_differ is the compare of every state block the device layer keeps. Clang
built its four-word sum with a NEON-to-core move per lane and spills between the
turns (75 instructions for 64 bytes; 1.2 ms a drawn frame in CPU capture g1,
finding C1). With intrinsics one move ends it. The Vita checks the form in use
against the portable one once at start and logs the answer.

Co-Authored-By: Claude Sonnet 5.6 <noreply@anthropic.com>
EOF
)"
```

---

### Task 2: An empty demoted set answers without a probe (finding C8)

**Why:** `Tracker::geometry_demoted` (every kept draw) and `Tracker::texture_check` ask `Demoted::contains`, which
hashes the address and reads a slot of a 1,024-entry table. Entries are added only when an unnoticed change was
found, which a clean run never logs: the set is empty and the answer is always no. About 7,900 samples.

**Exactness:** an empty set contains nothing; `size_` counts the entries (`insert` adds one, `clear` sets it to 0).
Read the class first: if anything else changes `addresses_` without `size_`, stop and report.

**Files:**
- Modify: `jet2/port/device/verify.h` (`Demoted::contains`)
- Test: `jet2/port/tests/device_cost/test_change.cpp` (existing cases, lines 148 to 168)

- [ ] **Step 1: The tests that pin the answer**

No new test can fail first: the answer does not change. The existing cases in `test_change.cpp` cover an empty set,
a set after `insert`, and a set after `clear`. Run the device tests and note that they pass.

- [ ] **Step 2: Implement**

In `Demoted::contains`, as its first line:

```cpp
        if (!size_) return false;   // nothing demoted, as in every run without an unnoticed change: no probe
```

- [ ] **Step 3: Run the device tests**

Expected: pass.

- [ ] **Step 4: Commit**

```bash
git add jet2/port/device/verify.h
git -c user.email="jaylon@kobo.io" -c diff.ignoreSubmodules=all commit -m "$(cat <<'EOF'
jet2 port: an empty demoted set answers without a probe

Every kept draw and every texture check asked the set, which holds something
only after an unnoticed change (CPU capture g1, finding C8).

Co-Authored-By: Claude Sonnet 5.6 <noreply@anthropic.com>
EOF
)"
```

---

### Task 3: A draw steps over the debug paths nothing switched on (findings C3, C7)

**Why:** every draw evaluates the `JSRF_SKIP` and `JSRF_ONLY` switches (two function-local statics with their guards,
a per-frame draw index) and calls `Dumping()` three times; `Dumping()` is a function with a seven-register prologue
that returns false for the whole run. About 25,000 samples together.

**Exactness:** with no switch set and no dump, the original code reaches `g_gpu->Submit(d)` with `skipA = skipB = -1`
and `only = -1`, so the draw is submitted; the new code submits it too. With a switch set or a dump running, the
original lines run unchanged. The draw index is then counted only in frames that use it; it restarts at each frame, so
a whole frame's indices are the same as before.

**Files:**
- Modify: `jet2/port/device/device_patches.py` (`DRAW_PATH`'s `Dumping` entry; new entries in `PER_DRAW`)
- Test: `jet2/port/tests/device_cost/test_patched_device.py`

- [ ] **Step 1: Write the failing test**

Add to `PatchedDevice` in `test_patched_device.py`:

```python
    def test_a_draw_steps_over_the_debug_paths_nothing_switched_on(self):
        device = patched('device.cpp')
        # the test that says no is inline; the rest of Dumping stays a call
        self.assertIn('static inline __attribute__((always_inline)) bool Dumping() {\n'
                      '\treturn (s_report || jet2::device::frame_dumps) && DumpingThisFrame();', device)
        self.assertIn('static bool DumpingThisFrame() {\n\tstatic long frame = ', device)
        placed = function(device, 'static void DrawPlaced(')
        fast = placed.index('if (!jet2_switches && !Dumping()) g_gpu->Submit(d);\n\t\telse {\n')
        skip = placed.index('// DEBUG: JSRF_SKIP=a-b')
        submit = placed.index('(only < 0 || drawIndex == only || drawIndex < 3))\n\t\tg_gpu->Submit(d);\n\t\t}\n')
        self.assertLess(fast, skip)
        self.assertLess(skip, submit)
        self.assertEqual(placed.count('g_gpu->Submit(d);'), 2)
```

- [ ] **Step 2: Run it to see it fail**

Run the device tests. Expected: `test_a_draw_steps_over_the_debug_paths_nothing_switched_on` fails on its first
assertion.

- [ ] **Step 3: Implement**

In `DRAW_PATH`, replace the entry anchored on `'static bool Dumping() {\n'` (the `after(...)` that adds the early
return) by:

```python
    # asked for at every draw, three times for a kept one: the test that says no is inline, the rest stays a call
    ('device.cpp', 'static bool Dumping() {\n',
     'static bool DumpingThisFrame();\n'
     'static inline __attribute__((always_inline)) bool Dumping() {\n'
     '\treturn (s_report || jet2::device::frame_dumps) && DumpingThisFrame();   // neither JSRF_DUMP nor a report: no\n'
     '}\n'
     'static bool DumpingThisFrame() {\n', 1, 'asked several times a draw'),
```

Add to `PER_DRAW`:

```python
    # C3: JSRF_SKIP, JSRF_ONLY and the dump's draw index are stepped over when none of them is on. A plain int, not
    # a guarded static: it is read at every draw. It is read at the first draw, as the two switches were, so a
    # switch given with --env is still seen.
    before('device.cpp', "\t\t// DEBUG: JSRF_SKIP=a-b leaves out the frame's draws a to b-1 (of those drawn here)\n",
           '\t\tstatic int jet2_switches = -1;   // [jet2/port] 1 when JSRF_SKIP or JSRF_ONLY is set\n'
           '\t\tif (jet2_switches < 0) jet2_switches = getenv("JSRF_SKIP") || getenv("JSRF_ONLY");\n'
           '\t\tif (!jet2_switches && !Dumping()) g_gpu->Submit(d);\n'
           '\t\telse {\n', 'no switch is on in play'),
    ('device.cpp', '(only < 0 || drawIndex == only || drawIndex < 3))\n\t\tg_gpu->Submit(d);\n',
     '(only < 0 || drawIndex == only || drawIndex < 3))\n\t\tg_gpu->Submit(d);\n\t\t}\n', 1, 'the end of it'),
```

Read the patched `DrawPlaced` once after the edit (`check_patches.py --out`): the `else {` block must hold exactly
the lines from the `// DEBUG: JSRF_SKIP` comment to the guarded `g_gpu->Submit(d);`, and the `if (s_slow) {` that
follows must be outside it.

- [ ] **Step 4: Run the device tests and the syntax check of `device.cpp`**

Expected: pass; the same warnings before and after.

- [ ] **Step 5: Commit**

```bash
git add jet2/port/device/device_patches.py jet2/port/tests/device_cost/test_patched_device.py
git -c user.email="jaylon@kobo.io" -c diff.ignoreSubmodules=all commit -m "$(cat <<'EOF'
jet2 port: a draw steps over the debug paths nothing switched on

Every draw evaluated JSRF_SKIP, JSRF_ONLY and a draw index, and called Dumping()
up to three times, a function that answers no for the whole run (CPU capture
g1, findings C3 and C7). The test that says no is now inline, and the switches'
lines run only when one is set or a dump is being written.

Co-Authored-By: Claude Sonnet 5.6 <noreply@anthropic.com>
EOF
)"
```

---

### Task 4: The reversed depth's numbers are made once a projection (finding C4)

**Why:** `ReverseDepth` runs for every draw: eight float compares against zero (each with a flags transfer from the
FPU), a double division and a negation, all from the projection matrix, which the game sets a few times a frame.
14,498 samples.

**Exactness:** the first three numbers depend only on `s_transforms[TS_PROJECTION]`. That matrix is written in two
places only: the device's initialiser (`memset(&s_transforms[i], 0, sizeof(XMatrix));` and the identity loop after
it) and `D3DDevice_SetTransform`. Both now step a count, and the numbers are made again when the count differs. The
fourth number (the z bias) is read from the render state for every draw as before, because the game writes render
states directly. Before you edit, confirm with a search of the patched `device.cpp` for `s_transforms` that there is
no third write; if there is one, stop and report.

**Files:**
- Modify: `jet2/port/device/device_patches.py` (`PER_DRAW`)
- Test: `jet2/port/tests/device_cost/test_patched_device.py`

- [ ] **Step 1: Write the failing test**

```python
    def test_the_reversed_depth_is_made_again_only_after_a_write_of_the_projection(self):
        device = patched('device.cpp')
        self.assertIn('static uint32_t s_projectionWrites = 1;', device)
        reverse = function(device, 'static void ReverseDepth(float out[4]) {')
        made = reverse.index('if (jet2_madeFor != s_projectionWrites) {')
        matrix = reverse.index('const XMatrix & p = s_transforms[TS_PROJECTION];')
        kept = reverse.index('memcpy(jet2_made, out, sizeof jet2_made);\n\t}\n')
        given = reverse.index('memcpy(out, jet2_made, sizeof jet2_made);')
        bias = reverse.index('out[3] = ')
        self.assertTrue(made < matrix < kept < given < bias)
        # both writers of the projection count
        self.assertEqual(device.count('s_projectionWrites++;'), 2)
        set_transform = function(device, 'void __stdcall D3DDevice_SetTransform(DWORD state, const XMatrix * matrix) {')
        self.assertIn('if (state == TS_PROJECTION) s_projectionWrites++;', set_transform)
```

- [ ] **Step 2: Run it to see it fail**

Run the device tests. Expected: the new test fails on its first assertion.

- [ ] **Step 3: Implement**

Add to `PER_DRAW`:

```python
    # C4: the reversed depth's first three numbers come from the projection alone; both of its writers count
    after('device.cpp', 'static XMatrix s_transforms[TS_MAX];\n',
          'static uint32_t s_projectionWrites = 1;   // [jet2/port] the writes of s_transforms[TS_PROJECTION] '
          '(ReverseDepth)\n', "the count of the projection's writes"),
    after('device.cpp', 'memset(&s_transforms[i], 0, sizeof(XMatrix));\n', '\t\ts_projectionWrites++;\n',
          'the initialiser writes every transform'),
    before('device.cpp',
           '\t// the game culls against the 4:3 view it asked for: widen its two side planes to what the window shows\n',
           '\tif (state == TS_PROJECTION) s_projectionWrites++;   // [jet2/port] ReverseDepth makes its numbers again\n',
           'the setter'),
    before('device.cpp', '\tconst XMatrix & p = s_transforms[TS_PROJECTION];\n\tbool perspective = ',
           '\t// [jet2/port] asked for every draw: made again only after a write of the projection (the count above)\n'
           '\tstatic uint32_t jet2_madeFor;\n\tstatic float jet2_made[3];\n'
           '\tif (jet2_madeFor != s_projectionWrites) {\n\tjet2_madeFor = s_projectionWrites;\n',
           'the memo of the three numbers'),
    after('device.cpp', '\tout[2] = perspective;\n',
          '\tmemcpy(jet2_made, out, sizeof jet2_made);\n\t}\n\tmemcpy(out, jet2_made, sizeof jet2_made);\n',
          'kept, and given to every draw'),
```

The `memset` is the first statement of the initialiser's braced loop over every transform, so the count steps once
for each of them there; once would do, and the cost is the device's creation only.

- [ ] **Step 4: Run the device tests and the syntax check of `device.cpp`**

Expected: pass; the same warnings.

- [ ] **Step 5: Commit**

```bash
git add jet2/port/device/device_patches.py jet2/port/tests/device_cost/test_patched_device.py
git -c user.email="jaylon@kobo.io" -c diff.ignoreSubmodules=all commit -m "$(cat <<'EOF'
jet2 port: the reversed depth's numbers are made once a projection

ReverseDepth made them from the projection matrix for every draw: eight float
compares and a double division (CPU capture g1, finding C4). The matrix has two
writers; both count, and the numbers are made again when the count differs. The
z bias is still read for every draw.

Co-Authored-By: Claude Sonnet 5.6 <noreply@anthropic.com>
EOF
)"
```

---

### Task 5: The scissor rounds up without libm (finding C6)

**Why:** `Prepare` computes the scissor rectangle for every draw with two calls of libm's `ceilf` (a third for a
narrowed draw). The Cortex-A9 has no rounding instruction, so each is a real call. `ceilf` alone has 11,140 samples.

**Exactness:** the three uses are `(LONG)ceilf(x)`. For every `x` whose ceiling fits a 32-bit integer,
`ceil_to_int(x)` below is that integer: truncation towards zero, plus one when a fraction was cut from a positive
value. For a NaN both give 0 on ARM (the conversion's result). Past the integer range the ARM conversion saturates,
and the guard keeps the sum from wrapping, so both give the largest integer.

**Files:**
- Create: `jet2/port/device/draw_math.h`
- Modify: `jet2/port/device/hooks.h` (the include), `jet2/port/device/device_patches.py` (`PER_DRAW`)
- Test: `jet2/port/tests/device_cost/test_draw_math.cpp` (create), `jet2/port/tests/device_cost/test_patched_device.py`

- [ ] **Step 1: Write the failing tests**

Create `jet2/port/tests/device_cost/test_draw_math.cpp` (if another test file of the folder defines doctest's main,
do not define it here; follow the folder's other test files for the includes):

```cpp
// Tests of jet2/port/device/draw_math.h.
#include <cmath>
#include <cstdint>

#include "doctest.h"

#include "draw_math.h"

using namespace jet2::device;

TEST_CASE("ceil_to_int is the ceiling of every value a scissor can hold") {
    for (float x : { 0.0f, -0.0f, 0.25f, 0.5f, 0.999999f, 1.0f, 1.000001f, 543.5f, 544.0f, 959.99994f, 960.0f,
                     -0.25f, -0.5f, -1.0f, -1.5f, -959.5f, 16777215.0f, 16777216.0f, -16777216.0f, 1e-30f, -1e-30f })
        CHECK(ceil_to_int(x) == int32_t(std::ceil(x)));
    // a sweep of eighths over the sizes of render targets, both signs
    for (int eighths = -8 * 4096; eighths <= 8 * 4096; eighths++) {
        const float x = float(eighths) / 8.0f;
        CHECK(ceil_to_int(x) == int32_t(std::ceil(x)));
    }
}
```

Add to `PatchedDevice` in `test_patched_device.py`:

```python
    def test_the_scissor_rounds_up_without_libm(self):
        device = patched('device.cpp')
        self.assertNotIn('ceilf(', function(device, 'static bool Prepare('))
        self.assertEqual(device.count('(LONG)jet2::device::ceil_to_int('), 3)
```

- [ ] **Step 2: Run them to see them fail**

Run the device tests. Expected: a compile error (`draw_math.h` not found).

- [ ] **Step 3: Implement**

Create `jet2/port/device/draw_math.h`:

```cpp
// Small arithmetic of a draw's set-up in host/device.cpp that libm made a call of.
#pragma once

#include <stdint.h>

namespace jet2::device {

// (int32_t)ceilf(x) without the call: the Cortex-A9 has no rounding instruction, so ceilf is a libm function, and
// Prepare asked it twice a draw for the scissor (CPU capture g1, finding C6). Truncation towards zero, plus one when
// that cut a fraction from a positive value. Equal to the cast of ceilf for every x whose ceiling is an int32_t; a
// NaN gives 0 on ARM in both forms, and past the range the ARM conversion saturates and the guard keeps the sum from
// wrapping, as the cast of ceilf saturates.
inline int32_t ceil_to_int(float x) {
    const int32_t whole = int32_t(x);
    return whole + int32_t(x > float(whole) && whole != INT32_MAX);
}

}  // namespace jet2::device
```

Add `#include "draw_math.h"` to `jet2/port/device/hooks.h`, in alphabetical order with the other headers of the
folder.

Add to `PER_DRAW`:

```python
    # C6: the scissor's two (a narrowed draw's three) ceilings, a libm call each (draw_math.h)
    ('device.cpp', '(LONG)ceilf(', '(LONG)jet2::device::ceil_to_int(', 3, 'no rounding instruction on the Cortex-A9'),
```

- [ ] **Step 4: Run the device tests and the syntax check of `device.cpp`**

Expected: pass; the same warnings.

- [ ] **Step 5: Commit**

```bash
git add jet2/port/device/draw_math.h jet2/port/device/hooks.h jet2/port/device/device_patches.py \
        jet2/port/tests/device_cost/test_draw_math.cpp jet2/port/tests/device_cost/test_patched_device.py
git -c user.email="jaylon@kobo.io" -c diff.ignoreSubmodules=all commit -m "$(cat <<'EOF'
jet2 port: the scissor rounds up without libm

Prepare called ceilf twice for every draw (CPU capture g1, finding C6); the
Cortex-A9 has no rounding instruction, so each was a libm call. ceil_to_int is
the same integer for every value in range.

Co-Authored-By: Claude Sonnet 5.6 <noreply@anthropic.com>
EOF
)"
```

---

### Task 6: The pixel key clears the words it uses (finding C5)

**Why:** `MakePixelKey` clears all 128 words of the key for every draw; only words 0 to 47 are ever written or
compared (`PIXEL_KEY_USED` is 48, `PIXEL_KEY_HDR` is 47). The other 80 must be zero, because a shader is named from
all 128, but they need not be cleared for every draw.

**Exactness:** `Prepare` is `MakePixelKey`'s only caller and runs on the game thread alone. Its key buffer becomes
static: zero at start, and nothing writes words 48 to 127, so they are zero for every draw as before. Confirm both
facts before the edit: search the patched `host/` files for `MakePixelKey(` (one call) and read every `key[` in
`MakePixelKey` and every `pixelKey[` in `device.cpp` (no index of 48 or more, no write through another name). If
either fails, stop and report.

**Files:**
- Modify: `jet2/port/device/device_patches.py` (`PER_DRAW`)
- Test: `jet2/port/tests/device_cost/test_patched_device.py`

- [ ] **Step 1: Write the failing test**

```python
    def test_the_pixel_key_clears_the_words_it_uses(self):
        shaders = patched('shaders.cpp')
        make = function(shaders, 'void MakePixelKey(uint32_t * key, bool combiners, const int * dimensions) {')
        self.assertIn('static_assert(PIXEL_KEY_HDR < 48', make)
        self.assertIn('memset(key, 0, 48 * sizeof *key);', make)
        self.assertNotIn('PIXEL_KEY_SIZE * sizeof *key', make)
        device = patched('device.cpp')
        self.assertIn('static_assert(PIXEL_KEY_USED == 48', device)
        self.assertIn('\tstatic uint32_t pixelKey[PIXEL_KEY_SIZE];', device)
        self.assertEqual(device.count('MakePixelKey('), 1)
```

- [ ] **Step 2: Run it to see it fail**

Run the device tests. Expected: the new test fails on its first assertion.

- [ ] **Step 3: Implement**

Add to `PER_DRAW`:

```python
    # C5: a key's words 48 to 127 are never written; they are zero once, in Prepare's static buffer, and only the
    # words in use are cleared for a draw
    ('shaders.cpp', '\tmemset(key, 0, PIXEL_KEY_SIZE * sizeof *key);\n',
     '\tstatic_assert(PIXEL_KEY_HDR < 48, "[jet2/port] a key uses its first 48 words (device.cpp, PIXEL_KEY_USED)");\n'
     '\tmemset(key, 0, 48 * sizeof *key);   // [jet2/port] the words in use; the rest stay zero (device.cpp, Prepare)\n',
     1, 'the words in use'),
    ('device.cpp', '\tuint32_t pixelKey[PIXEL_KEY_SIZE];\n',
     '\tstatic_assert(PIXEL_KEY_USED == 48, "[jet2/port] the words MakePixelKey clears (shaders.cpp)");\n'
     '\tstatic uint32_t pixelKey[PIXEL_KEY_SIZE];   // [jet2/port] zero past the words MakePixelKey clears and writes\n',
     1, 'zero once'),
```

- [ ] **Step 4: Run the device tests and the syntax check of `device.cpp` and `shaders.cpp`**

Expected: pass; the same warnings.

- [ ] **Step 5: Commit**

```bash
git add jet2/port/device/device_patches.py jet2/port/tests/device_cost/test_patched_device.py
git -c user.email="jaylon@kobo.io" -c diff.ignoreSubmodules=all commit -m "$(cat <<'EOF'
jet2 port: the pixel key clears the words it uses

MakePixelKey cleared 512 bytes for every draw; a key writes and compares its
first 48 words (CPU capture g1, finding C5). The other 80 are zero once, in
Prepare's buffer, which is now static.

Co-Authored-By: Claude Sonnet 5.6 <noreply@anthropic.com>
EOF
)"
```

---

### Task 7: The draw distance factor is kept with the distance it was made from (finding C2)

**Why:** the game asks `HostDrawDistance()` inside its per-element loops (effect elements, scattered pieces, stage
objects). Each call calls `ReadOptions()` (a function that tests a flag and returns), tests a `logged` flag, converts
an integer and divides. 17,863 samples in the two functions.

**Exactness:** the factor is `g_options.objectDistance / 500.0f`, a function of that integer alone. The kept factor is
returned only while the integer equals the one it was made from; any change (the settings menu, a network session's
options) makes it again by the same expression. The kept distance starts at -1, which the option never holds (it is
clamped to 500 to 10000 when read and is not negative before), so the first call takes the original path and reads
the options as before.

**Files:**
- Modify: `jet2/port/device/device_patches.py` (`PER_DRAW`), `jet2/port/device/check_patches.py` (the files `--out`
  writes)
- Test: `jet2/port/tests/device_cost/test_patched_device.py`

- [ ] **Step 1: Write the failing test**

```python
    def test_the_draw_distance_factor_is_kept_with_its_distance(self):
        window = patched('window.cpp')
        distance = function(window, 'extern "C" float HostDrawDistance(void) {')
        kept = distance.index('if (g_options.objectDistance == jet2_distance) return jet2_factor;')
        read = distance.index('ReadOptions();')
        made = distance.index('jet2_distance = g_options.objectDistance;\n'
                              '\treturn jet2_factor = g_options.objectDistance / 500.0f;')
        self.assertTrue(kept < read < made)
        self.assertIn('static int jet2_distance = -1;', distance)
```

- [ ] **Step 2: Run it to see it fail**

Run the device tests. Expected: an error reading `window.cpp` from the output folder (it is not written yet).

- [ ] **Step 3: Implement**

In `jet2/port/device/check_patches.py`, the loop that writes the patched copies:

```python
            for name in ('device.cpp', 'textures.cpp', 'shaders.cpp', 'window.cpp'):
```

Add to `PER_DRAW`:

```python
    # C2: asked for every effect element and stage object. The factor is a function of the distance alone, so it is
    # kept with the distance it was made from; -1 is no distance, so the first call reads the options as before.
    ('window.cpp', 'extern "C" float HostDrawDistance(void) {\n\tReadOptions();\n',
     'extern "C" float HostDrawDistance(void) {\n'
     '\tstatic int jet2_distance = -1;   // [jet2/port] the distance jet2_factor was made from\n'
     '\tstatic float jet2_factor;\n'
     '\tif (g_options.objectDistance == jet2_distance) return jet2_factor;\n'
     '\tReadOptions();\n', 1, 'the kept factor'),
    ('window.cpp', '\treturn g_options.objectDistance / 500.0f;\n',
     '\tjet2_distance = g_options.objectDistance;\n\treturn jet2_factor = g_options.objectDistance / 500.0f;\n', 1,
     'made again when the distance differs'),
```

Check that `g_options.objectDistance` cannot be -1: read its declaration and default in Jet2's host headers and the
clamp in `ReadOptions`. If it can, stop and report.

- [ ] **Step 4: Run the device tests and the syntax check of `window.cpp`**

Expected: pass; the same warnings.

- [ ] **Step 5: Commit**

```bash
git add jet2/port/device/device_patches.py jet2/port/device/check_patches.py \
        jet2/port/tests/device_cost/test_patched_device.py
git -c user.email="jaylon@kobo.io" -c diff.ignoreSubmodules=all commit -m "$(cat <<'EOF'
jet2 port: the draw distance factor is kept with the distance it was made from

The game asks for it in its per-element loops; each call went through
ReadOptions, a flag test and a division (CPU capture g1, finding C2). The kept
factor is returned while the distance is the one it was made from.

Co-Authored-By: Claude Sonnet 5.6 <noreply@anthropic.com>
EOF
)"
```

---

## After the tasks (the main session)

1. Review the diff, merge into `claude/wt-jet2-port`, run the full Vita build.
2. Device run on the title with the GXM renderer and the M29b bank: the log must hold
   `device: compare self-check passed`, no `CRITICAL`, no skipped draw; the picture at two shot frames is compared
   with the build before (same bank, `shot_diff.py`): 0 differing pixels expected, since every fix is exact.
3. Timing with `JET2_FRAME_PHASES=1` at matched content (scene 0's draws and indices, not seconds): the draw phase
   against 22.1 to 24.7 ms at the flyover's start. Record in the results file, with a Razor CPU capture's samples
   for `words_differ`'s callers, `ReverseDepth`, `ceilf`, `Dumping` and `HostDrawDistance`.
