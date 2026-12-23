# M29c Game Thread Waste Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or
> superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Remove the game thread's three certain wastes (audit findings C1 to C3) without changing the picture, and add
the two counters that decide whether the vertex constant blocks can be made smaller (finding 3.2).

**Architecture:** Jet2's clone is never modified: the game and host edits are anchored text edits applied to the build's
shadow copy. Task 1 is a game edit, Tasks 2, 3 and 5 are host edits in `jet2/port/device/device_patches.py`, and
Task 4 changes the port's own GXM renderer.

**Tech Stack:** C++ (VitaSDK clang for the port build, host g++ for the PC tests, doctest), Python 3 patch lists and
tests, WSL.

**Spec:** `docs/superpowers/notes/2026-12-22-m29-performance-audit.md`

## Global Constraints

- Jet2 (`C:\Users\jaylo\jsrf-ref\Jet2`) is never modified. It has no licence file: nothing of it is copied into our repository. Its sources change only in our build's shadow copy, through the anchored edit lists; an anchor is the shortest text that occurs exactly the stated number of times.
- Never commit game data, generated shader sources, a shader bank, a screenshot, a log or a build output.
- Every fix here is exact: the picture, the sound and the game's results do not change. A change that is not exact is not part of this plan.
- Every libgxm, shader or kernel fact comes from the SDK reference by line, cited in a comment at the code that relies on it.
- Code is readable: descriptive names, small functions, a comment for anything not obvious that says what and why and cites its source. Follow the style of the file being changed. LF line endings. Builds and tests are warning-free (`-Wall -Wextra -Werror`).
- Commits: one logical change each; `git -c user.email="jaylon@kobo.io" -c diff.ignoreSubmodules=all commit`; never `git add -A`; the message ends with `Co-Authored-By: Claude Sonnet 5.6 <noreply@anthropic.com>`. Never `git stash`. The worktree has one uncommitted edit that is not ours to commit: `jet2/port/gxm/check_patches.py`.
- Only the main session uses the devkit. WSL: one heavy build at a time, at most 8 jobs for an agent.
- No install, no download, no advisor.
- All paths below are relative to the worktree `C:\Users\jaylo\jsrf-wt\jet2-port` (in WSL `/mnt/c/Users/jaylo/jsrf-wt/jet2-port`). Commands that start with `wsl` are PowerShell; the `git` blocks are Git Bash.

---

## File structure

| File | Change | What it is for |
|---|---|---|
| `jet2/port/game/game_patches.py` | modify | Task 1: the game edit that leaves the gamma ramp out |
| `jet2/port/tests/game/test_game_patches.py` | modify | Task 1: its test |
| `jet2/port/device/temporary_rows.h` | create | Task 2: two constant rows written for a scope and put back |
| `jet2/port/device/hooks.h` | modify | Tasks 2, 5: includes the new headers into `host/device.cpp` |
| `jet2/port/device/device_patches.py` | modify | Tasks 2, 3, 5: the edits of Jet2's `host/device.cpp` and `host/shaders.cpp` |
| `jet2/port/tests/device_cost/test_patched_device.py` | create | Tasks 2, 3, 5: reads the patched copies |
| `jet2/port/tests/device_cost/run.sh` | modify | Task 2: runs that test |
| `jet2/port/tests/device_cost/test_draw_path.cpp` | modify | Task 2: test of the rows |
| `jet2/port/gxm/encode.h`, `encode.cpp`, `stats.h`, `stats.cpp`, `gpu_gxm.cpp` | modify | Task 4: the slot bytes by kind |
| `jet2/port/tests/ring/test_records.cpp`, `jet2/port/tests/device/test_device.cpp` | modify | Task 4: its tests |
| `jet2/port/device/address_check.h` | create | Task 5: the counts of the address register check |
| `jet2/port/device/options.h`, `options.cpp`, `hooks.cpp` | modify | Task 5: its switch and its log line |
| `jet2/port/device/check_patches.py` | modify | Task 5: also writes the patched `shaders.cpp` |
| `jet2/port/tests/device_cost/test_address_check.cpp` | create | Task 5: test of the counts and the switch |

Tasks run in order. Task 3 and Task 5 use what Task 2 creates (the `PLACEMENT` list, `test_patched_device.py`).

Two rulings of the main session's review (2026-12-22):

- **Task 5 waits for Task 4's device check.** Its follow-up is worth planning only when Task 4's flyover shows at
  least 110 vertex constant blocks a frame (Task 5, Step 6). Below that, Task 5 is not implemented at all.
- **The full Vita build is the main session's.** Several plans are implemented at once, each in its own worktree, and
  WSL takes one heavy build at a time. An implementer runs every test script a step names, and in place of
  `scripts/jet2_port_build.sh` compiles the patched host files with `-fsyntax-only` and the flags of the last build
  (read from `~/.cache/jet2-port`, which it does not write). The main session builds the merged result. An implementer
  working in another worktree than `jet2-port` reads every path below in its own worktree.

---

### Task 1: No gamma ramp in the Vita tick (finding C1)

**Why:** `CActMan::IdleSub` builds three 256-entry ramps and commits them every tick (0.41% of game thread samples,
about 0.12 ms a tick). The commit is `D3DDevice_SetGammaRamp`, an empty function in Jet2's `host/device.cpp` (line 2121),
and nothing that runs reads the ramp again: a grep over the whole built game source finds `setGammaRampChannel` and
`commitGammaRamp` called only from these four lines; the only other reader of the ramp, `allocateSomeMember` (and
`freeSomeMember`, which writes back what it handed out), is declared and defined in `MUSASHI/MGameGL.cpp` and never
called. The arguments come from `GraphicsSettings::getGraphicsSetting`, which only reads an array. So leaving the lines
out changes nothing.

**Files:**
- Modify: `jet2/port/game/game_patches.py` (`GAME_EDITS`)
- Test: `jet2/port/tests/game/test_game_patches.py`

**Interfaces:**
- Consumes: `GAME_EDITS` entries are `(file of the shadow tree, old text, new text, occurrences, why)`; the build
  (`jet2/port/build/shadow.py`) fails when the count differs. Game units are compiled with `-D__vita__`.
- Produces: nothing later tasks use.

The file the build compiles is Jet2's overlay `src/JSRF/Event/ActMan.cpp` (lines 1265-1268), which replaces
`Jet2Decomp/src/JSRF/Event/ActMan.cpp` in the shadow tree.

- [ ] **Step 1: Write the failing test**

In `jet2/port/tests/game/test_game_patches.py`, change the imports and add the constants and the class:

```python
"""jet2/port/game/game_patches.py's edits: the texture-change rewrite on sample text shaped like the game's draw code,
and the gamma ramp edit on the clone's file."""
import os
import runpy
import unittest
from pathlib import Path

PATCHES = runpy.run_path(str(Path(__file__).resolve().parents[2] / 'game' / 'game_patches.py'))
once = PATCHES['ask_for_texture_once']

JET2 = Path(os.environ.get('JET2', '/mnt/c/Users/jaylo/jsrf-ref/Jet2'))
# the game file the build compiles: Jet2's overlay over the decompiled one
ACTMAN = JET2 / 'src' / 'JSRF' / 'Event' / 'ActMan.cpp'
```

(`CHANGE` and `TextureOnce` stay as they are.) Before `if __name__ == '__main__':` add:

```python
@unittest.skipUnless(ACTMAN.is_file(), 'no Jet2 clone')
class GammaRamp(unittest.TestCase):
    def test_the_vita_build_leaves_the_ramp_out_of_the_tick(self):
        text = ACTMAN.read_text(encoding='latin-1')   # universal newlines: LF, as in the shadow tree
        edits = [edit for edit in PATCHES['GAME_EDITS'] if edit[0] == 'JSRF/Event/ActMan.cpp']
        self.assertEqual(len(edits), 1)
        _, old, new, count, _ = edits[0]
        self.assertEqual((text.count(old), count), (1, 1))
        before, rest = text.replace(old, new).split('#ifndef __vita__\n', 1)
        guarded, after = rest.split('#endif\n', 1)
        self.assertEqual(guarded, old)
        for call in ('setGammaRampChannel(', 'commitGammaRamp()'):
            self.assertIn(call, guarded)
            self.assertNotIn(call, before + after)
```

- [ ] **Step 2: Run it and see it fail**

```powershell
wsl -e bash -lc "cd /mnt/c/Users/jaylo/jsrf-wt/jet2-port && PYTHONDONTWRITEBYTECODE=1 python3 jet2/port/tests/game/test_game_patches.py"
```

Expected: `FAIL: test_the_vita_build_leaves_the_ramp_out_of_the_tick`, `AssertionError: 0 != 1`.

- [ ] **Step 3: Implement**

In `jet2/port/game/game_patches.py`, add above `GAME_EDITS = [`:

```python
# The four lines of CActMan::IdleSub that build and commit the gamma ramp, every tick.
GAMMA_RAMP = ('\t\tg_graphicsCOMChild->setGammaRampChannel(GSF(G_CONTRAST_R), GSF(G_LUMINANCE_R), CHANNEL_R);\n'
              '\t\tg_graphicsCOMChild->setGammaRampChannel(GSF(G_CONTRAST_G), GSF(G_LUMINANCE_G), CHANNEL_G);\n'
              '\t\tg_graphicsCOMChild->setGammaRampChannel(GSF(G_CONTRAST_B), GSF(G_LUMINANCE_B), CHANNEL_B);\n'
              '\t\tg_graphicsCOMChild->commitGammaRamp();\n')
```

and add as the last entry of `GAME_EDITS`:

```python
    # The commit ends in D3DDevice_SetGammaRamp, which does nothing in Jet2's host/device.cpp, and no code that runs
    # reads the ramp again (its only other reader, allocateSomeMember, has no caller, nor has freeSomeMember). The
    # settings are only read. So the Vita build leaves the four lines out, and the picture is the same.
    ('JSRF/Event/ActMan.cpp', GAMMA_RAMP,
     '\t\t// The Vita build builds no gamma ramp: D3DDevice_SetGammaRamp is empty in the host\'s device.cpp and nothing\n'
     '\t\t// else reads the ramp (jet2/port/game/game_patches.py).\n'
     '#ifndef __vita__\n' + GAMMA_RAMP + '#endif\n', 1,
     'no gamma ramp is built for a function that does nothing'),
```

- [ ] **Step 4: Run the tests**

```powershell
wsl -e bash -lc "cd /mnt/c/Users/jaylo/jsrf-wt/jet2-port && bash jet2/port/tests/game/run.sh"
wsl -e bash -lc "cd /mnt/c/Users/jaylo/jsrf-wt/jet2-port && JET2=/mnt/c/Users/jaylo/jsrf-ref/Jet2 bash scripts/jet2_port_build.sh"
wsl -e bash -lc "wc -c < ~/.cache/jet2-port/compile-failures.txt; grep -n -A6 '#ifndef __vita__' ~/.cache/jet2-port/src/JSRF/Event/ActMan.cpp"
```

Expected: the tests pass; the build ends with exit code 0; `compile-failures.txt` has 0 bytes; the shadow copy shows
the four calls between `#ifndef __vita__` and `#endif`.

- [ ] **Step 5: Commit**

```bash
cd /c/Users/jaylo/jsrf-wt/jet2-port
git add jet2/port/game/game_patches.py jet2/port/tests/game/test_game_patches.py
git -c user.email="jaylon@kobo.io" -c diff.ignoreSubmodules=all commit -m "jet2 port: the Vita tick builds no gamma ramp nothing applies (M29c C1)" -m "Co-Authored-By: Claude Sonnet 5.6 <noreply@anthropic.com>"
```

- [ ] **Step 6: Device check (main session only)**

A Razor CPU capture like `jet2.out\opt\profile-port-title-pad-null.md` (null renderer, title flyover).
`GraphicsCOMChild::setGammaRampChannel` must be gone from the functions table (today 0.41% of samples, rank 38). The
picture is unchanged, because the host never applied a ramp. The change is exact and free: it stays whatever the
profile's other rows do.

---

### Task 2: Placement changes two constant rows in place (finding C2)

**Why:** For each small draw it has to place, `PlaceOf` (in Jet2's `host/device.cpp`) copies all 192 vertex constants
(3,072 bytes) to set rows 58 and 59 to the viewport's scale and offset, then runs the vertex program on the CPU on the
copy. Writing the two rows into the table itself and putting them back costs 64 bytes of copying instead.

This is safe, and why:
- `s_constants` is a `static` of `device.cpp`. In the patched file it has five uses: its declaration, the two writers
  (`D3DDevice_SetVertexShaderConstant` and `D3DDevice_SetVertexShader`, through `GxmSet`), `Prepare`'s copy into
  `s_programConstants`, and `PlaceOf`. Nothing dumps or hashes it (`DumpDraw` prints `s_programConstants`).
- All D3D calls are on the game thread. The kept-draw verifier thread is given only ranges of guest memory; the vblank,
  watchdog and shader compile threads make no call that touches the constants.
- `RunVertexProgram` (Jet2 `host/shaders.cpp`) takes `const float c[192][4]` and writes only its own locals and `pos`.
- The rows come back with the same bytes, so `GxmSet`'s compare and `s_gxmState` are unaffected, and
  `jet2::device::CopiedRegisters` (`constants_memo.h`) compares counters, not contents.
- `PlaceOf` returns from inside its vertex loop as well as after it. The restore is therefore a destructor of an object
  declared at the function's own level: no return can miss it.

**Files:**
- Create: `jet2/port/device/temporary_rows.h`
- Create: `jet2/port/tests/device_cost/test_patched_device.py`
- Modify: `jet2/port/device/hooks.h` (includes), `jet2/port/device/device_patches.py` (new `PLACEMENT` list and
  `HOST_EDITS`), `jet2/port/tests/device_cost/run.sh`
- Test: `jet2/port/tests/device_cost/test_draw_path.cpp`, `jet2/port/tests/device_cost/test_patched_device.py`

**Interfaces:**
- Consumes: `check_patches.py --jet2 <clone> --out <folder>` writes the patched `device.cpp` (build, GXM and device
  edits). `HOST_EDITS` entries are `(file of host/, old, new, count, why)`, applied in list order.
- Produces: `jet2::device::TemporaryRows` with `void write(float (*rows)[4], const float (&first)[4], const float
  (&second)[4])`; the list `PLACEMENT` in `device_patches.py`, placed after `DRAW_PATH` in `HOST_EDITS`; in the test,
  `patched(name)`, `function(text, signature)` and the class `PatchedDevice`.

- [ ] **Step 1: Write the failing tests**

In `jet2/port/tests/device_cost/test_draw_path.cpp`, add `#include "temporary_rows.h"` after `#include "placement.h"`
and add at the end of the file:

```cpp
static float sum_inside(float (*table)[4], bool write) {
    const float scale[4] = {1, 2, 3, 4}, offset[4] = {5, 6, 7, 8};
    TemporaryRows rows;
    if (write) rows.write(table + 1, scale, offset);
    return table[1][0] + table[2][3];   // leaves from inside the scope: the rows come back on this path too
}

TEST_CASE("two rows of a table are written for a scope and put back on every way out of it") {
    float table[4][4], original[4][4];
    for (int i = 0; i < 16; i++) table[i / 4][i % 4] = float(100 + i);
    memcpy(original, table, sizeof table);
    CHECK(sum_inside(table, true) == 1 + 8);
    CHECK(memcmp(table, original, sizeof table) == 0);
    CHECK(sum_inside(table, false) == 104 + 111);
    CHECK(memcmp(table, original, sizeof table) == 0);
}
```

Create `jet2/port/tests/device_cost/test_patched_device.py`:

```python
#!/usr/bin/env python3
"""What Jet2's host files look like after every patch list: jet2/port/device/check_patches.py writes the patched
copies and these tests read them. Needs a Jet2 clone (JET2)."""
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

PORT = Path(__file__).resolve().parents[2]
JET2 = Path(os.environ.get('JET2', '/mnt/c/Users/jaylo/jsrf-ref/Jet2'))


def patched(name):
    """host/<name> after the build's, the GXM renderer's and the device layer's edits."""
    with tempfile.TemporaryDirectory() as out:
        result = subprocess.run([sys.executable, str(PORT / 'device' / 'check_patches.py'), '--jet2', str(JET2),
                                 '--out', out], capture_output=True, text=True)
        if result.returncode:
            raise AssertionError(result.stdout + result.stderr)
        return (Path(out) / name).read_text(encoding='latin-1')


def function(text, signature):
    """One function's text, from its signature to the brace that closes it at the start of a line."""
    start = text.index(signature)
    return text[start:text.index('\n}\n', start) + 3]


@unittest.skipUnless((JET2 / 'host' / 'device.cpp').is_file(), 'no Jet2 clone')
class PatchedDevice(unittest.TestCase):
    def test_placement_runs_the_program_on_the_games_constants_with_two_rows_put_back(self):
        place_of = function(patched('device.cpp'), 'static Place PlaceOf(')
        self.assertNotIn('memcpy(c', place_of)
        self.assertNotIn('static float c[192][4]', place_of)
        self.assertIn('viewportRows.write(s_constants + 58, scale, offset);', place_of)
        self.assertIn('v, s_constants, pos);', place_of)
        # declared at the function's own level before the first write, so every return below restores
        self.assertLess(place_of.index('\n\tjet2::device::TemporaryRows viewportRows;'),
                        place_of.index('if (programmed) {'))


if __name__ == '__main__':
    unittest.main()
```

In `jet2/port/tests/device_cost/run.sh`, inside the `if [ -f "$JET2/host/device.cpp" ]; then` branch, after the
`check_patches.py` line add:

```bash
    JET2="$JET2" PYTHONDONTWRITEBYTECODE=1 python3 "$tests_dir/test_patched_device.py"
```

- [ ] **Step 2: Run them and see them fail**

```powershell
wsl -e bash -lc "cd /mnt/c/Users/jaylo/jsrf-wt/jet2-port && bash jet2/port/tests/device_cost/run.sh"
wsl -e bash -lc "cd /mnt/c/Users/jaylo/jsrf-wt/jet2-port && PYTHONDONTWRITEBYTECODE=1 python3 jet2/port/tests/device_cost/test_patched_device.py"
```

Expected: the first stops at the compile with `temporary_rows.h: No such file or directory`; the second fails with
`'memcpy(c' unexpectedly found`.

- [ ] **Step 3: Implement**

Create `jet2/port/device/temporary_rows.h`:

```cpp
// Two rows of a table of float4 registers, written for the length of a scope and then put back as they were.
// Jet2's host/device.cpp PlaceOf runs a vertex program on the CPU with the viewport's scale and offset in c58 and c59,
// as the GPU's copy of the constants has them (Prepare). The rows are written into the game's table itself, so that
// the other 190 registers are not copied for each draw placed (device_patches.py, PLACEMENT).
#pragma once

#include <string.h>

namespace jet2::device {

class TemporaryRows {
public:
    TemporaryRows() = default;
    TemporaryRows(const TemporaryRows &) = delete;
    TemporaryRows & operator=(const TemporaryRows &) = delete;
    ~TemporaryRows() {
        if (rows_) memcpy(rows_, saved_, sizeof saved_);
    }

    // Writes two rows at `rows`, once in this object's life; what they held comes back when it ends.
    void write(float (*rows)[4], const float (&first)[4], const float (&second)[4]) {
        rows_ = rows;
        memcpy(saved_, rows, sizeof saved_);
        memcpy(rows[0], first, sizeof first);
        memcpy(rows[1], second, sizeof second);
    }

private:
    float (*rows_)[4] = nullptr;
    float saved_[2][4] = {};
};

}  // namespace jet2::device
```

In `jet2/port/device/hooks.h`, add between `#include "recent.h"` and `#include "tracker.h"`:

```cpp
#include "temporary_rows.h"
```

In `jet2/port/device/device_patches.py`, add after the `DRAW_PATH` list:

```python
# PlaceOf's vertex program reads the game's constant table with c58 and c59 set for the viewport. They are written in
# place and put back (temporary_rows.h) instead of in a copy of all 192 registers made for every such draw. Only the
# game thread touches s_constants, and RunVertexProgram only reads it. These come after DRAW_PATH, one of whose edits
# is anchored on the line the first of these replaces.
PLACEMENT = [
    ('device.cpp', 'static float c[192][4];\n\tXMatrix all;',
     'jet2::device::TemporaryRows viewportRows;   // of s_constants: put back at every return\n\tXMatrix all;', 1,
     'declared here, so that every return below restores the rows'),
    ('device.cpp', '\t\tmemcpy(c, s_constants, sizeof c);\n', '', 1, 'no copy of the constants'),
    ('device.cpp', 'memcpy(c[58], scale, 16);\n\t\t\tmemcpy(c[59], offset, 16);',
     'viewportRows.write(s_constants + 58, scale, offset);', 1, 'the two rows, saved first'),
    ('device.cpp', 'v, c, pos);', 'v, s_constants, pos);', 1, "the program reads the game's table"),
]
```

and change the `HOST_EDITS` line to:

```python
HOST_EDITS = TEXTURES + MEMO + GEOMETRY + COUNTERS + DRAW_PATH + PLACEMENT + AFTER_GXM
```

The patched block of `PlaceOf` then reads:

```cpp
	jet2::device::TemporaryRows viewportRows;   // of s_constants: put back at every return
	XMatrix all;
	if (programmed) {
		if (!(s_constantMode & 0x10)) {
			float scale[4] = { ... };    // as before
			float offset[4] = { ... };   // as before
			viewportRows.write(s_constants + 58, scale, offset);
		}
	} else if (!transformed) {
```

- [ ] **Step 4: Run the tests**

```powershell
wsl -e bash -lc "cd /mnt/c/Users/jaylo/jsrf-wt/jet2-port && bash jet2/port/tests/device_cost/run.sh"
wsl -e bash -lc "cd /mnt/c/Users/jaylo/jsrf-wt/jet2-port && JET2=/mnt/c/Users/jaylo/jsrf-ref/Jet2 bash scripts/jet2_port_build.sh"
wsl -e bash -lc "wc -c < ~/.cache/jet2-port/compile-failures.txt"
```

Expected: the doctest cases and the Python test pass, `check_patches.py` reports that every anchor matches, the build
ends with exit code 0 and `compile-failures.txt` has 0 bytes.

- [ ] **Step 5: Commit**

```bash
cd /c/Users/jaylo/jsrf-wt/jet2-port
git add jet2/port/device/temporary_rows.h jet2/port/device/hooks.h jet2/port/device/device_patches.py jet2/port/tests/device_cost/test_draw_path.cpp jet2/port/tests/device_cost/test_patched_device.py jet2/port/tests/device_cost/run.sh
git -c user.email="jaylon@kobo.io" -c diff.ignoreSubmodules=all commit -m "jet2 port: placement writes c58 and c59 in place instead of copying 192 constants (M29c C2)" -m "Co-Authored-By: Claude Sonnet 5.6 <noreply@anthropic.com>"
```

- [ ] **Step 6: Device check (main session only)**

The saving is estimated at 2 to 5 us a call and 40 to 50 calls a title frame (0.1 to 0.25 ms), which one run may not
show. Read it with Task 3's run: the title screen's `CTitleScreen` draw time with `JET2_ACTOR_TIMES=1` (2.00 ms at
build bd0718cb) should not rise, and the title screen's picture must be the same. The change is exact and free: it
stays whether or not the line moves.

---

### Task 3: A title screen's small draw is placed by its first vertex (finding C3)

**Why:** While the title screen draws, `PlaceQuick` answers `PLACE_UNKNOWN` for every draw of at most 24 vertices,
because the title may move such a draw outward. `DrawKept` then returns false after all its work, so a draw whose
geometry is kept goes the long way every frame (index scan, fetch, expand, `PlaceOf` over the vertices, streamed
draw). `CTitleScreen` costs 33 us a draw against 19 on average.

For a draw whose state cannot stretch it (`jet2::device::may_stretch` false), `PlaceOf` returns `PLACE_MIDDLE` at the
first vertex it finds on the picture. If that is vertex 0, it returns in its first turn of the loop whatever the other
vertices are. So fetching vertex 0 alone and running `PlaceOf` up to that test gives the long way's exact answer:

| What a later reader sees | Long way, vertex 0 on the picture | Short way |
|---|---|---|
| returned place | `PLACE_MIDDLE` | `PLACE_MIDDLE` |
| `s_placeMove` (read by `Prepare`) | 0 | 0 |
| `s_placeLow`, `s_placeHigh`, `s_placeTop`, `s_placeBottom` (read by `DumpDraw`, only when dumping; `DrawKept` returns early then) | -1 | -1 |
| `s_placeW` (read by `DumpDraw`) | not written | not written |

There is no case the first vertex cannot tell: no other vertex is read before that return. When vertex 0 is not on the
picture (also a NaN x), the short way answers `PLACE_UNKNOWN` and the draw goes the long way as before. `PlaceOf`'s
code after the loop must never decide from one vertex, which is why the one-vertex call returns right after the early
exit. The kept geometry holds the same vertices and indices the long way would stream (`DrawKept` has just verified
them). `on_picture` is strict, so a quad whose first vertex lies exactly on the left edge (x 0) still goes the long way.

**Files:**
- Modify: `jet2/port/device/device_patches.py` (two entries of `DRAW_PATH`, three entries added to `PLACEMENT`)
- Test: `jet2/port/tests/device_cost/test_patched_device.py`

**Interfaces:**
- Consumes (from Task 2): the `PLACEMENT` list; `PatchedDevice`, `patched(name)`, `function(text, signature)`. From
  Jet2's `device.cpp`: `Place PlaceOf(uint16_t attributes, UINT count)` (reads `s_fetched`), `uint16_t Fetch(UINT
  first, UINT count, const BYTE * up, UINT upStride)` (fills `s_fetched`, returns the attributes), `bool TitleDraw()`,
  `jet2::device::on_picture` and `may_stretch` (`placement.h`).
- Produces: in the patched `device.cpp`, `bool StateMayStretch(const XTextureInfo & target, bool transformed)`,
  `PlaceOf(..., bool firstVertexOnly = false)` and `Place PlaceFromFirstVertex(UINT vertexCount, UINT firstVertex)`.

- [ ] **Step 1: Write the failing test**

Add to the class `PatchedDevice` in `jet2/port/tests/device_cost/test_patched_device.py`:

```python
    def test_a_title_draw_that_cannot_stretch_is_placed_by_its_first_vertex(self):
        device = patched('device.cpp')
        place_of = function(device, 'static Place PlaceOf(')
        self.assertIn('static Place PlaceOf(uint16_t attributes, UINT count, bool firstVertexOnly = false) {', place_of)
        # the one-vertex call leaves right after PlaceOf's own early exit, before a second vertex is read
        self.assertIn('return PLACE_MIDDLE;\n\t\tif (firstVertexOnly) return PLACE_UNKNOWN;', place_of)
        helper = function(device, 'static Place PlaceFromFirstVertex(')
        self.assertIn('if (vertexCount > 24 || !TitleDraw()) return PLACE_UNKNOWN;', helper)
        self.assertIn('if (StateMayStretch(XDecodeTexture(s_renderTarget), transformed)) return PLACE_UNKNOWN;', helper)
        self.assertIn('return PlaceOf(Fetch(firstVertex, 1, nullptr, 0), vertexCount, true);', helper)
        kept = function(device, 'static bool DrawKept(')
        self.assertIn('if (place == PLACE_UNKNOWN) place = PlaceFromFirstVertex(e.vertexCount, first + e.low);\n'
                      '\tif (place == PLACE_UNKNOWN) return false;', kept)
        # one rule for what the state allows, for PlaceOf and for the helper
        self.assertEqual(device.count('jet2::device::may_stretch('), 1)
        self.assertIn('const bool jet2_stretchable = StateMayStretch(jet2_target, transformed);', place_of)
```

- [ ] **Step 2: Run it and see it fail**

```powershell
wsl -e bash -lc "cd /mnt/c/Users/jaylo/jsrf-wt/jet2-port && PYTHONDONTWRITEBYTECODE=1 python3 jet2/port/tests/device_cost/test_patched_device.py"
```

Expected: the new test fails, the signature with `firstVertexOnly` not found.

- [ ] **Step 3: Implement**

All in `jet2/port/device/device_patches.py`.

(a) In `DRAW_PATH`, replace the entry anchored on `'static float c[192][4];\n\tXMatrix all;'` (its text computes
`jet2_textured`, `jet2_scene`, `jet2_target`, `jet2_fullView` and `jet2_stretchable` inline) with:

```python
    before('device.cpp', 'static float c[192][4];\n\tXMatrix all;',
           'const XTextureInfo jet2_target = XDecodeTexture(s_renderTarget);\n'
           '\tconst bool jet2_stretchable = StateMayStretch(jet2_target, transformed);\n'
           '\tif (!jet2_stretchable && !(count <= 24 && TitleDraw())) return PLACE_MIDDLE;\n\t',
           'nothing but the middle possible'),
```

(b) In `DRAW_PATH`, replace the entry anchored on `'bottom = std::max(bottom, y);'` with:

```python
    after('device.cpp', 'bottom = std::max(bottom, y);',
          '\n\t\tif (!jet2_stretchable && jet2::device::on_picture(low, high, jet2_target.width)) return PLACE_MIDDLE;'
          '\n\t\tif (firstVertexOnly) return PLACE_UNKNOWN;   // PlaceFromFirstVertex fetched no second vertex',
          'on the picture, so the title screen does not move it'),
```

(c) Add above the `PLACEMENT` list:

```python
# The state half of the placement, asked by PlaceOf and by PlaceFromFirstVertex.
STATE_MAY_STRETCH = (
    '// Whether the state lets a draw be stretched or extended at all (jet2/port/device/placement.h may_stretch);\n'
    '// target: the render target.\n'
    'static bool StateMayStretch(const XTextureInfo & target, bool transformed) {\n'
    '\tconst bool textured = D3D__TextureState[0][TSS_COLOROP] > 1 && s_textures[0];\n'
    '\tbool scene = false;\n'
    '\tfor (int i = 0; textured && i < 4; i++)\n'
    '\t\tif (s_textures[i] && D3D__TextureState[i][TSS_COLOROP] > 1 && s_sceneTargets.count(s_textures[i]->Data)) '
    'scene = true;\n'
    '\tconst bool fullView = s_viewport.X == 0 && s_viewport.Y == 0 && s_viewport.Width >= target.width && '
    's_viewport.Height >= target.height;\n'
    '\treturn jet2::device::may_stretch(textured, scene, fullView, transformed, D3D__RenderState[RS_LIGHTING] != 0, '
    's_menu);\n'
    '}\n\n')

PLACE_FROM_FIRST_VERTEX = (
    '// PlaceQuick answers UNKNOWN for a title draw of at most 24 vertices only because the title may move it outward.\n'
    '// When its state cannot stretch it, PlaceOf leaves at its first vertex on the picture with PLACE_MIDDLE, whatever\n'
    '// the other vertices are. So one vertex is fetched: on the picture, the kept geometry is drawn in the middle (with\n'
    '// s_placeMove 0, as after the long way); off it, the draw goes the long way as before.\n'
    'static Place PlaceFromFirstVertex(UINT vertexCount, UINT firstVertex) {\n'
    '\tif (vertexCount > 24 || !TitleDraw()) return PLACE_UNKNOWN;\n'
    '\tconst bool transformed = !CurrentProgramObject() && (s_vertexHandle & 0xE) == 4;\n'
    '\tif (StateMayStretch(XDecodeTexture(s_renderTarget), transformed)) return PLACE_UNKNOWN;\n'
    '\treturn PlaceOf(Fetch(firstVertex, 1, nullptr, 0), vertexCount, true);\n'
    '}\n\n')
```

(d) Add at the end of `PLACEMENT`:

```python
    ('device.cpp', 'static Place PlaceOf(uint16_t attributes, UINT count) {\n',
     STATE_MAY_STRETCH + 'static Place PlaceOf(uint16_t attributes, UINT count, bool firstVertexOnly = false) {\n', 1,
     'one rule for what the state allows, and one vertex can be asked about'),
    before('device.cpp', 'static bool DrawKept(DWORD type, UINT count, const WORD * indices, UINT first) {\n',
           PLACE_FROM_FIRST_VERTEX, "a title draw's place from one vertex"),
    ('device.cpp', 'Place place = PlaceQuick(e.vertexCount);\n\tif (place == PLACE_UNKNOWN) return false;',
     'Place place = PlaceQuick(e.vertexCount);\n'
     '\tif (place == PLACE_UNKNOWN) place = PlaceFromFirstVertex(e.vertexCount, first + e.low);\n'
     '\tif (place == PLACE_UNKNOWN) return false;', 1, "a title draw's kept geometry is drawn"),
```

- [ ] **Step 4: Run the tests**

```powershell
wsl -e bash -lc "cd /mnt/c/Users/jaylo/jsrf-wt/jet2-port && bash jet2/port/tests/device_cost/run.sh"
wsl -e bash -lc "cd /mnt/c/Users/jaylo/jsrf-wt/jet2-port && JET2=/mnt/c/Users/jaylo/jsrf-ref/Jet2 bash scripts/jet2_port_build.sh"
wsl -e bash -lc "wc -c < ~/.cache/jet2-port/compile-failures.txt"
```

Expected: all tests pass, every anchor matches, the build ends with exit code 0 and `compile-failures.txt` has 0 bytes.

- [ ] **Step 5: Commit**

```bash
cd /c/Users/jaylo/jsrf-wt/jet2-port
git add jet2/port/device/device_patches.py jet2/port/tests/device_cost/test_patched_device.py
git -c user.email="jaylon@kobo.io" -c diff.ignoreSubmodules=all commit -m "jet2 port: a title screen's small draw is placed by its first vertex and drawn from kept geometry (M29c C3)" -m "Co-Authored-By: Claude Sonnet 5.6 <noreply@anthropic.com>"
```

- [ ] **Step 6: Device check (main session only)**

A title run. The log's line every two seconds reads `... a frame N draws (M kept), ...`. In the flyover, N minus M is
43 to 52 today (mostly 47 to 50) and is expected to fall toward about 14. That these are the title's small draws is
inferred (no counter separates the reasons), so this number is the proof: **if N minus M does not move, revert this
commit** (`git revert`). `CTitleScreen`'s draw time with `JET2_ACTOR_TIMES=1` (2.00 ms, 1.70 of it inside draw calls,
51 draws) should fall; the saving is estimated at 0.15 to 0.5 ms, on the title only. The sweeping strips of the title
screen must leave the picture's sides as before.

---

### Task 4: The slot bytes split by kind (finding 3.2, first counter)

**Why:** The GXM renderer writes about 1.7 KB a draw into the frame slot, which is uncached memory (3.23 ms a MiB
measured on this device): about 3 ms a frame at 605 draws. The log gives only the total. Whether a follow-up can pay
depends on how much of it is vertex constant blocks. This task only counts.

**Files:**
- Modify: `jet2/port/gxm/encode.h` (`RecorderStats`), `jet2/port/gxm/encode.cpp` (`Recorder::submit`),
  `jet2/port/gxm/stats.h` (`Stats`), `jet2/port/gxm/stats.cpp` (`operator-`, `stats_line`),
  `jet2/port/gxm/gpu_gxm.cpp` (`GxmDevice::stats`)
- Test: `jet2/port/tests/ring/test_records.cpp`, `jet2/port/tests/device/test_device.cpp`

**Interfaces:**
- Consumes: `Recorder::submit` puts one block in the slot a draw: new vertex constants, new pixel constants, vertices,
  indices, each rounded up to 16 bytes; `slot_bytes` is the sum. A reused constant block adds nothing.
- Produces: in `RecorderStats` and `Stats`, the `uint64_t` totals `vertex_constant_bytes`, `vertex_constant_blocks`,
  `pixel_constant_bytes`, `pixel_constant_blocks`, `stream_bytes`, `stream_blocks`; the `gxm:` line carries them per
  frame.

- [ ] **Step 1: Write the failing tests**

Add to `jet2/port/tests/ring/test_records.cpp`, after the case "records: an unchanged generation means no constant
byte is read":

```cpp
TEST_CASE("records: the slot bytes are counted by kind: vertex constants, pixel constants, vertices and indices") {
    Path path;
    SampleDraw sample;
    jet2::gxm::DrawInfo info(sample.draw);
    info.vertex_generation = 7;
    info.pixel_generation = 3;
    path.recorder.submit(sample.draw, info);  // 336 + 528 of constants, 128 of vertices, 16 of indices
    path.recorder.submit(sample.draw, info);  // the constants are reused
    sample.draw.geometry = &g_geometry;       // kept: nothing new at all
    sample.draw.vertices = nullptr;
    sample.draw.indices = nullptr;
    path.recorder.submit(sample.draw, info);
    const jet2::gxm::RecorderStats stats = path.recorder.stats();
    CHECK(stats.vertex_constant_blocks == 1);
    CHECK(stats.vertex_constant_bytes == 336);
    CHECK(stats.pixel_constant_blocks == 1);
    CHECK(stats.pixel_constant_bytes == 528);
    CHECK(stats.stream_blocks == 2);
    CHECK(stats.stream_bytes == 2 * (128 + 16));
    CHECK(stats.slot_bytes == stats.vertex_constant_bytes + stats.pixel_constant_bytes + stats.stream_bytes);
    path.play();
}
```

Add to `jet2/port/tests/device/test_device.cpp`, after the case "device: constants of an unchanged generation are not
copied again":

```cpp
TEST_CASE("device: the stats line splits the slot bytes into vertex constants, pixel constants and streams") {
    Harness h;
    Scene s(h);
    h.device->Submit(s.draw);  // 400 of vertex constants (the program's buffer), 528 of pixel, 48 + 16 of streams
    h.device->Submit(s.draw);  // the constants are reused
    const jet2::gxm::Stats stats = h.device->stats();
    CHECK(stats.vertex_constant_blocks == 1);
    CHECK(stats.vertex_constant_bytes == 400);
    CHECK(stats.pixel_constant_blocks == 1);
    CHECK(stats.pixel_constant_bytes == 528);
    CHECK(stats.stream_blocks == 2);
    CHECK(stats.stream_bytes == 128);
    // no frame was presented, so the line's "per frame" numbers are the totals
    const std::string line = jet2::gxm::stats_line(stats, 1000000000u);
    CHECK(line.find("per frame 2.0 draws, 1.0 KB to slots (vertex constants 0.4 KB in 1.0 blocks, pixel constants "
                    "0.5 KB in 1.0, vertices and indices 0.1 KB in 2.0), game thread waited") != std::string::npos);
    h.drain();
}
```

- [ ] **Step 2: Run them and see them fail**

```powershell
wsl -e bash -lc "cd /mnt/c/Users/jaylo/jsrf-wt/jet2-port && bash jet2/port/tests/ring/run.sh"
```

Expected: the compile fails, `RecorderStats` has no member `vertex_constant_blocks`.

- [ ] **Step 3: Implement**

In `jet2/port/gxm/encode.h`, in `struct RecorderStats`, after the `slot_bytes` line add:

```cpp
    // slot_bytes by kind. A block is one draw's new part of that kind; a reused constant block is not one.
    uint64_t vertex_constant_bytes = 0, vertex_constant_blocks = 0;
    uint64_t pixel_constant_bytes = 0, pixel_constant_blocks = 0;
    uint64_t stream_bytes = 0, stream_blocks = 0;  // the vertices and indices of draws that bring them
```

In `jet2/port/gxm/encode.cpp`, `Recorder::submit`, replace

```cpp
    const uint32_t total = new_vertex_constants + new_pixel_constants + aligned(stream_bytes) + aligned(indices_bytes);
```

with

```cpp
    const uint32_t new_streams = aligned(stream_bytes) + aligned(indices_bytes);
    const uint32_t total = new_vertex_constants + new_pixel_constants + new_streams;
```

and replace

```cpp
        stats_.slot_bytes += total;
```

with

```cpp
        stats_.slot_bytes += total;
        stats_.vertex_constant_bytes += new_vertex_constants;
        stats_.vertex_constant_blocks += new_vertex_constants != 0;
        stats_.pixel_constant_bytes += new_pixel_constants;
        stats_.pixel_constant_blocks += new_pixel_constants != 0;
        stats_.stream_bytes += new_streams;
        stats_.stream_blocks += new_streams != 0;
```

In `jet2/port/gxm/stats.h`, in `struct Stats`, after the `slot_bytes` line add:

```cpp
    uint64_t vertex_constant_bytes = 0, vertex_constant_blocks = 0;  // slot_bytes by kind (encode.h RecorderStats)
    uint64_t pixel_constant_bytes = 0, pixel_constant_blocks = 0;
    uint64_t stream_bytes = 0, stream_blocks = 0;
```

In `jet2/port/gxm/stats.cpp`, in `operator-`, after the `d.slot_bytes` line add:

```cpp
    d.vertex_constant_bytes = now.vertex_constant_bytes - before.vertex_constant_bytes;
    d.vertex_constant_blocks = now.vertex_constant_blocks - before.vertex_constant_blocks;
    d.pixel_constant_bytes = now.pixel_constant_bytes - before.pixel_constant_bytes;
    d.pixel_constant_blocks = now.pixel_constant_blocks - before.pixel_constant_blocks;
    d.stream_bytes = now.stream_bytes - before.stream_bytes;
    d.stream_blocks = now.stream_blocks - before.stream_blocks;
```

and replace `stats_line` with:

```cpp
std::string stats_line(const Stats& d, uint64_t elapsed_ns) {
    // Per frame, so that lines at different frame rates compare; a second without a frame shows totals.
    const double frames = d.frames ? static_cast<double>(d.frames) : 1.0;
    const double seconds = static_cast<double>(elapsed_ns) / 1e9;
    const auto kb = [frames](uint64_t bytes) { return static_cast<double>(bytes) / frames / 1024.0; };
    const auto a_frame = [frames](uint64_t count) { return static_cast<double>(count) / frames; };
    char line[512];
    std::snprintf(line, sizeof line,
                  "gxm: %u frames in %.1f s; per frame %.1f draws, %.1f KB to slots (vertex constants %.1f KB in %.1f "
                  "blocks, pixel constants %.1f KB in %.1f, vertices and indices %.1f KB in %.1f), game thread waited: "
                  "for a frame slot %.2f ms, for the render thread %.2f ms; slot overflows %u, dropped draws %u, "
                  "failed creations %u, shaders %u found %u missing",
                  static_cast<unsigned>(d.frames), seconds, a_frame(d.draws), kb(d.slot_bytes),
                  kb(d.vertex_constant_bytes), a_frame(d.vertex_constant_blocks), kb(d.pixel_constant_bytes),
                  a_frame(d.pixel_constant_blocks), kb(d.stream_bytes), a_frame(d.stream_blocks),
                  static_cast<double>(d.gpu_wait_ns) / frames / 1e6, static_cast<double>(d.render_wait_ns) / frames / 1e6,
                  static_cast<unsigned>(d.slot_overflows), static_cast<unsigned>(d.dropped_draws),
                  static_cast<unsigned>(d.failed_creations), static_cast<unsigned>(d.bank_hits),
                  static_cast<unsigned>(d.bank_misses));
    return line;
}
```

In `jet2/port/gxm/gpu_gxm.cpp`, `GxmDevice::stats`, after `stats.slot_bytes = recorder.slot_bytes;` add:

```cpp
    stats.vertex_constant_bytes = recorder.vertex_constant_bytes;
    stats.vertex_constant_blocks = recorder.vertex_constant_blocks;
    stats.pixel_constant_bytes = recorder.pixel_constant_bytes;
    stats.pixel_constant_blocks = recorder.pixel_constant_blocks;
    stats.stream_bytes = recorder.stream_bytes;
    stats.stream_blocks = recorder.stream_blocks;
```

- [ ] **Step 4: Run the tests**

```powershell
wsl -e bash -lc "cd /mnt/c/Users/jaylo/jsrf-wt/jet2-port && bash jet2/port/tests/ring/run.sh && bash jet2/port/tests/device/run.sh && bash jet2/port/tests/sink/run.sh"
```

Expected: all three pass, their ThreadSanitizer runs and Vita compiles included. `tests/device/run.sh` uses
`jet2/port/gxm/check_patches.py`, which has an uncommitted change in this worktree: run it here and do not commit that
file.

- [ ] **Step 5: Commit**

```bash
cd /c/Users/jaylo/jsrf-wt/jet2-port
git add jet2/port/gxm/encode.h jet2/port/gxm/encode.cpp jet2/port/gxm/stats.h jet2/port/gxm/stats.cpp jet2/port/gxm/gpu_gxm.cpp jet2/port/tests/ring/test_records.cpp jet2/port/tests/device/test_device.cpp
git -c user.email="jaylon@kobo.io" -c diff.ignoreSubmodules=all commit -m "jet2 gxm: the slot bytes are counted by kind (M29c)" -m "Co-Authored-By: Claude Sonnet 5.6 <noreply@anthropic.com>"
```

- [ ] **Step 6: Device check (main session only)**

A title run with `--renderer gxm` (bank and options as `jet2.out\port1\jet2.cfg`, `--run-for 104`). In the flyover
(title seconds 48 to 76) read the `gxm:` lines and record, a frame: KB and blocks of vertex constants, of pixel
constants, and of vertices and indices. The total must be what it was (280 to 430 KB a frame at 240 to 320 draws in
the baseline of build 0a67bce9; 1,035 KB at 605 draws in `port1`) and the three parts must add up to it. Nothing is to
be saved here. The number of vertex constant blocks a frame goes into Task 5's decision.

---

### Task 5: Does any program read below c96 through a0? (finding 3.2, second counter)

**Why:** A changed vertex block is up to 3,392 bytes: a header and 192 registers. All 127 vertex programs of the bank
read directly only c58, c59 and c96 to c111; everything else is `Constant(a0 + 96..118)` (draw-path report, D1). So
c0 to c57 and c60 to c95 (1,504 bytes) are read only if the relative address register a0 is negative, and a0 comes from
vertex data. A follow-up could stop copying those registers, but only if no draw ever reads them. The port's code runs
the game only on the Vita (Jet2's PC build has no null renderer and none of our edits), so the check is made on the
Vita with the null renderer, behind `JET2_CHECK_ADDRESS`.

**Files:**
- Create: `jet2/port/device/address_check.h`, `jet2/port/tests/device_cost/test_address_check.cpp`
- Modify: `jet2/port/device/options.h`, `jet2/port/device/options.cpp`, `jet2/port/device/hooks.h`,
  `jet2/port/device/hooks.cpp`, `jet2/port/device/device_patches.py`, `jet2/port/device/check_patches.py`
- Test: `jet2/port/tests/device_cost/test_address_check.cpp`, `jet2/port/tests/device_cost/test_patched_device.py`

**Interfaces:**
- Consumes (from Task 2): `PatchedDevice`, `patched(name)`, `function(text, signature)`, the `HOST_EDITS` line with
  `PLACEMENT`. From Jet2: `RunVertexProgram(const DWORD * program, UINT length, const float v[16][4], const float
  c[192][4], float pos[4])`, whose lambda `operand` reads a relative constant with
  `if (Field(in[3], 1, 1)) index += a0;`; `static void Submit(gpu::Topology, uint16_t attributes, UINT vertexCount)`,
  through which every draw with fetched vertices passes.
- Produces: `jet2::device::reads_through_address(const uint32_t * program, size_t instructions)`, the global
  `jet2::device::address_check`, the option `--check-address` (`Options::check_address`), and the log line
  `address register: ...`.

- [ ] **Step 1: Write the failing tests**

Create `jet2/port/tests/device_cost/test_address_check.cpp`:

```cpp
// The address register check (address_check.h): which programs it runs, what it counts and the line it logs.
#include "doctest.h"

#include <string>

#include "address_check.h"
#include "options.h"

using namespace jet2::device;

TEST_CASE("address check: a program reads through a0 when an instruction up to its last one says so") {
    const uint32_t plain[8] = {0, 0, 0, 0, 0, 0, 0, 1};        // two instructions, the second ends the program
    const uint32_t relative[8] = {0, 0, 0, 0, 0, 0, 0, 3};     // the last one reads through a0
    const uint32_t after_end[8] = {0, 0, 0, 1, 0, 0, 0, 2};    // what follows the end is not part of the program
    CHECK_FALSE(reads_through_address(plain, 2));
    CHECK(reads_through_address(relative, 2));
    CHECK_FALSE(reads_through_address(after_end, 2));
}

TEST_CASE("address check: draws with a negative a0 and with a read below c96 are counted since the start") {
    AddressCheck check;
    check.begin_draw();
    check.read(0, 107);
    check.read(57, 164);
    check.end_draw(100);
    check.begin_draw();
    check.read(-60, 58);   // c58 is copied in any case
    check.end_draw(4);
    check.begin_draw();
    check.read(-3, 93);
    check.end_draw(6);
    char line[200];
    REQUIRE(check.line(2000000, line, sizeof line));
    CHECK(std::string(line) ==
          "address register: 3 draws (110 vertices) read constants through a0, 2 with a0 < 0, 1 below c96; "
          "lowest a0 -60");
    CHECK_FALSE(check.line(2500000, line, sizeof line));   // once a second
    CHECK(check.line(3000000, line, sizeof line));
}

TEST_CASE("address check: its option") {
    Options options;
    CHECK_FALSE(options.check_address);
    CHECK(apply_option(options, "--check-address", "1"));
    CHECK(options.check_address);
    CHECK(apply_option(options, "--check-address", "0"));
    CHECK_FALSE(options.check_address);
}
```

Add to the class `PatchedDevice` in `jet2/port/tests/device_cost/test_patched_device.py`:

```python
    def test_the_address_check_sees_every_draws_vertices_and_every_relative_read(self):
        device = patched('device.cpp')
        self.assertIn('if (Dumping() || jet2::device::address_check.on) return false;',
                      function(device, 'static bool DrawKept('))
        self.assertIn('if (jet2::device::address_check.on) CheckAddressRegister(attributes, vertexCount);',
                      function(device, 'static void Submit('))
        self.assertIn('RunVertexProgram(object->program.data(), instructions, v, c, pos);',
                      function(device, 'static void CheckAddressRegister('))
        self.assertIn('jet2::device::address_check.read(a0, index);', patched('shaders.cpp'))
```

- [ ] **Step 2: Run them and see them fail**

```powershell
wsl -e bash -lc "cd /mnt/c/Users/jaylo/jsrf-wt/jet2-port && bash jet2/port/tests/device_cost/run.sh"
wsl -e bash -lc "cd /mnt/c/Users/jaylo/jsrf-wt/jet2-port && PYTHONDONTWRITEBYTECODE=1 python3 jet2/port/tests/device_cost/test_patched_device.py"
```

Expected: the first stops with `address_check.h: No such file or directory`; the second fails in the new test.

- [ ] **Step 3: Implement**

Create `jet2/port/device/address_check.h`:

```cpp
// A measurement for the GXM renderer's constant blocks (the M29 audit note, section 3, item 2): do the game's NV2A
// vertex programs ever read a constant below c[96] through the relative address register a0? A vertex block carries
// c0-c57 and c60-c95, which the programs can reach only that way, with a negative a0.
//
// On only with JET2_CHECK_ADDRESS=1 and the null renderer (hooks.cpp). Then no geometry is kept, every vertex of a
// draw whose program reads a constant through a0 is run on the CPU (host/device.cpp CheckAddressRegister), and
// host/shaders.cpp RunVertexProgram reports each such read here. All on the game thread.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

namespace jet2::device {

// True when an instruction of the program (four words each) reads a constant through a0: bit 1 of the fourth word, as
// RunVertexProgram reads it. Bit 0 of that word marks the last instruction.
inline bool reads_through_address(const uint32_t * program, size_t instructions) {
    for (size_t n = 0; n < instructions; n++) {
        const uint32_t word = program[4 * n + 3];
        if (word & 2) return true;
        if (word & 1) break;
    }
    return false;
}

class AddressCheck {
public:
    bool on = false;

    // One relative read: the value of a0 and the register it named. c58 and c59 are copied into a block in any case.
    void read(int a0, int index) {
        if (a0 < draw_a0_) draw_a0_ = a0;
        if (index != 58 && index != 59 && index < draw_index_) draw_index_ = index;
    }
    void begin_draw() { draw_a0_ = draw_index_ = NONE; }
    void end_draw(uint32_t vertices) {
        draws_++;
        vertices_ += vertices;
        negative_ += draw_a0_ < 0;
        below_ += draw_index_ < FIRST_PROGRAM_CONSTANT;
        if (draw_a0_ < lowest_) lowest_ = draw_a0_;
    }
    // The totals since the start, once a second; false between.
    bool line(uint64_t now_us, char * out, size_t size) {
        if (now_us - since_us_ < 1000000) return false;
        since_us_ = now_us;
        snprintf(out, size,
                 "address register: %u draws (%llu vertices) read constants through a0, %u with a0 < 0, %u below c96; "
                 "lowest a0 %d",
                 draws_, static_cast<unsigned long long>(vertices_), negative_, below_, lowest_ == NONE ? 0 : lowest_);
        return true;
    }

private:
    static constexpr int NONE = 1 << 30;   // no relative read yet
    static constexpr int FIRST_PROGRAM_CONSTANT = 96;
    int draw_a0_ = NONE;
    int draw_index_ = NONE;
    int lowest_ = NONE;
    uint32_t draws_ = 0, negative_ = 0, below_ = 0;
    uint64_t vertices_ = 0;
    uint64_t since_us_ = 0;
};

inline AddressCheck address_check;

}  // namespace jet2::device
```

In `jet2/port/device/options.h`, add to the comment at the top:

```cpp
//   --check-address 1|0          with the null renderer, count the draws that read constants below c96 through a0
//                                (JET2_CHECK_ADDRESS; address_check.h)
```

and to `struct Options`, after `bool verify_thread = true;`:

```cpp
    bool check_address = false;
```

In `jet2/port/device/options.cpp`, in `apply_option`, before `return false;` add:

```cpp
    if (name == "--check-address") return apply_switch(options.check_address, value);
```

In `jet2/port/device/hooks.h`, add `#include "address_check.h"` directly after `#include "../profile/game_hooks.h"`.

In `jet2/port/device/hooks.cpp`:
1. add `#include <string.h>` after `#include <stdlib.h>`;
2. in `load_options`, after the `JET2_VERIFY_THREAD` line add

```cpp
    if (const char * value = getenv("JET2_CHECK_ADDRESS")) apply_option(options, "--check-address", value);
```

3. at the end of `load_options` add

```cpp
    const char * renderer = getenv("JET2_RENDERER");   // host/renderer.cpp: anything but "gxm" is the null one
    address_check.on = options.check_address && (!renderer || strcmp(renderer, "gxm"));
    if (options.check_address)
        HostLog("device: address register check %s",
                address_check.on ? "on: no geometry is kept" : "off: it needs --renderer null");
```

4. at the end of `frame_end` add

```cpp
    static char check[200];
    if (address_check.on && address_check.line(now_us(), check, sizeof check)) HostLog("%s", check);
```

In `jet2/port/device/device_patches.py`, add after the `PLACEMENT` list:

```python
ADDRESS_HEADER = (Path(__file__).resolve().parent / 'address_check.h').as_posix()

CHECK_ADDRESS_REGISTER = (
    '// The address register check (jet2/port/device/address_check.h): every vertex fetched for a draw whose program\n'
    '// reads a constant through a0 is run on the CPU, with the constants as the GPU gets them (c58 and c59 as Prepare\n'
    '// writes them).\n'
    'static void CheckAddressRegister(uint16_t attributes, UINT vertexCount) {\n'
    '\tVertexShaderObject * object = CurrentProgramObject();\n'
    '\tif (!object || object->program.empty()) return;\n'
    '\tconst UINT instructions = (UINT)object->program.size() / 4;\n'
    '\tif (!jet2::device::reads_through_address((const uint32_t *)object->program.data(), instructions)) return;\n'
    '\tstatic float c[192][4];\n'
    '\tmemcpy(c, s_constants, sizeof c);\n'
    '\tif (!(s_constantMode & 0x10)) {\n'
    '\t\tfloat scale[4] = { s_viewport.Width * 0.5f, s_viewport.Height * -0.5f, s_viewport.MaxZ - s_viewport.MinZ, 0 };\n'
    '\t\tfloat offset[4] = { s_viewport.X + s_viewport.Width * 0.5f, s_viewport.Y + s_viewport.Height * 0.5f, '
    's_viewport.MinZ, 0 };\n'
    '\t\tmemcpy(c[58], scale, 16);\n'
    '\t\tmemcpy(c[59], offset, 16);\n'
    '\t}\n'
    '\tUINT floats = 0;\n'
    '\tint at[16];\n'
    '\tfor (int i = 0; i < 16; i++) {\n'
    '\t\tat[i] = attributes & (1 << i) ? (int)floats : -1;\n'
    '\t\tif (at[i] >= 0) floats += 4;\n'
    '\t}\n'
    '\tjet2::device::address_check.begin_draw();\n'
    '\tfor (UINT n = 0; n < vertexCount; n++) {\n'
    '\t\tconst float * vertex = s_fetched.data() + (size_t)n * floats;\n'
    '\t\tfloat v[16][4], pos[4];\n'
    '\t\tfor (int i = 0; i < 16; i++) memcpy(v[i], at[i] >= 0 ? vertex + at[i] : s_vertexData[i], 16);\n'
    '\t\tRunVertexProgram(object->program.data(), instructions, v, c, pos);\n'
    '\t}\n'
    '\tjet2::device::address_check.end_draw(vertexCount);\n'
    '}\n\n')

# The address register check (address_check.h). Off, each edit of device.cpp is one test of a flag.
ADDRESS_CHECK = [
    after('shaders.cpp', '#include "xd3d.h"\n', f'#include "{ADDRESS_HEADER}"   // jet2/port/device\n',
          'the address register check'),
    ('shaders.cpp', 'if (Field(in[3], 1, 1)) index += a0;',
     'if (Field(in[3], 1, 1)) {\n\t\t\t\tindex += a0;\n'
     '\t\t\t\tif (jet2::device::address_check.on) jet2::device::address_check.read(a0, index);\n\t\t\t}',
     1, 'each read through a0 is told to the check, when it is on'),
    before('device.cpp', '// Draws the vertices in s_fetched through the indices in s_expanded.\n',
           CHECK_ADDRESS_REGISTER, 'the check of one draw'),
    ('device.cpp', 'if (s_expanded.empty() || !vertexCount) return;\n\tPlace place = Dumping()',
     'if (s_expanded.empty() || !vertexCount) return;\n'
     '\tif (jet2::device::address_check.on) CheckAddressRegister(attributes, vertexCount);\n'
     '\tPlace place = Dumping()', 1, 'every draw that brings its vertices'),
    ('device.cpp', 's_watching = nullptr;\n\tif (Dumping()) return false;',
     's_watching = nullptr;\n\tif (Dumping() || jet2::device::address_check.on) return false;', 1,
     'while checking no geometry is kept or drawn, so every draw brings its vertices'),
]
```

and change the `HOST_EDITS` line to:

```python
HOST_EDITS = TEXTURES + MEMO + GEOMETRY + COUNTERS + DRAW_PATH + PLACEMENT + ADDRESS_CHECK + AFTER_GXM
```

In `jet2/port/device/check_patches.py`, replace

```python
            for name in ('device.cpp', 'textures.cpp'):
```

with

```python
            for name in ('device.cpp', 'textures.cpp', 'shaders.cpp'):
```

- [ ] **Step 4: Run the tests**

```powershell
wsl -e bash -lc "cd /mnt/c/Users/jaylo/jsrf-wt/jet2-port && bash jet2/port/tests/device_cost/run.sh"
wsl -e bash -lc "cd /mnt/c/Users/jaylo/jsrf-wt/jet2-port && JET2=/mnt/c/Users/jaylo/jsrf-ref/Jet2 bash scripts/jet2_port_build.sh"
wsl -e bash -lc "wc -c < ~/.cache/jet2-port/compile-failures.txt"
```

Expected: all tests pass, every anchor matches, the build ends with exit code 0 and `compile-failures.txt` has 0 bytes.

- [ ] **Step 5: Commit**

```bash
cd /c/Users/jaylo/jsrf-wt/jet2-port
git add jet2/port/device/address_check.h jet2/port/device/options.h jet2/port/device/options.cpp jet2/port/device/hooks.h jet2/port/device/hooks.cpp jet2/port/device/device_patches.py jet2/port/device/check_patches.py jet2/port/tests/device_cost/test_address_check.cpp jet2/port/tests/device_cost/test_patched_device.py
git -c user.email="jaylon@kobo.io" -c diff.ignoreSubmodules=all commit -m "jet2 port: a check of which draws read constants below c96 through a0 (M29c)" -m "Co-Authored-By: Claude Sonnet 5.6 <noreply@anthropic.com>"
```

- [ ] **Step 6: Device check (main session only)**

Two runs with `--renderer null` and `--env JET2_CHECK_ADDRESS=1` in `jet2.cfg` (remove the line afterwards):
1. the title, `--run-for 104`;
2. the first stage, adding `--env JSRF_START=3,60,6` and `--env JSRF_AUTO=1`.

The log says `device: address register check on: no geometry is kept`. The options are read at the end of the first
frame, so that frame's draws are not counted. These runs are slow (every draw goes the long way and the skinned
vertices run on the CPU): their frame rates measure nothing, and a run may need a longer `--run-for` to reach the
flyover or the stage (the `address register:` line's draw count shows how far it came). Read the last
`address register:` line of each run.

The follow-up (copy the header, c58, c59 and c96 upward only; draw-path report D1) is worth planning when both hold:
- both runs report `0 below c96`;
- Task 4's flyover shows at least 110 vertex constant blocks a frame. Each block saves 1,504 bytes, about 4.6 us at
  3.23 ms a MiB, so that is at least 0.5 ms a frame.

If `below c96` is not 0, the follow-up is not planned as written. The count is an upper bound, because the check runs
every fetched vertex, also ones no index names. A run shows only what was drawn in it, so a follow-up plan must still
say what happens with a program that was never seen.

---

## Self-review

- Anchors, counted in the real files (`C:\Users\jaylo\jsrf-ref\Jet2` at 837fa76, and for `device.cpp` also in the
  patched copy of the last build). Each occurs exactly once:
  - `src/JSRF/Event/ActMan.cpp`: the four gamma lines (`GAMMA_RAMP`).
  - `host/device.cpp`: `static float c[192][4];\n\tXMatrix all;`, `memcpy(c, s_constants, sizeof c);`, the two
    `memcpy(c[58]...)`/`memcpy(c[59]...)` lines together, `v, c, pos);`, the `PlaceOf` signature line, the `DrawKept`
    signature line, `Place place = PlaceQuick(e.vertexCount);` with its `return false`, `bottom = std::max(bottom, y);`,
    the comment above `Submit`, `Submit`'s first two lines, `s_watching = nullptr;` with the `Dumping()` line.
  - `host/shaders.cpp`: `#include "xd3d.h"`, `if (Field(in[3], 1, 1)) index += a0;`.
  - `jet2/port/gxm/encode.cpp`: the `const uint32_t total = ...` line and `stats_.slot_bytes += total;`; and
    `gpu_gxm.cpp`: `stats.slot_bytes = recorder.slot_bytes;`.
- The code blocks of this plan were extracted and checked in memory, writing no file:
  - the device edits after Task 2, after Task 3 and after Task 5, after the build's and the GXM renderer's edits and in
    the three orders `check_patches.py` tries: no anchor failed, and the `PatchedDevice` tests of each step pass (the
    first one fails on today's edits);
  - Task 1's edit and test against the clone's `ActMan.cpp`;
  - the two new headers with their test cases, with host g++ `-Wall -Wextra -Werror` (syntax only).
  The patched `device.cpp` and `shaders.cpp`, and `hooks.cpp` with Task 5's lines, also pass a syntax check with the
  port build's clang flags. No build was made and no test suite of the repository was run.
- No existing test reads the text of the `gxm:` line that Task 4 changes.
- Names used across tasks agree: `TemporaryRows::write`, `PLACEMENT`, `patched`, `function`, `PatchedDevice`,
  `StateMayStretch`, `PlaceFromFirstVertex`, `firstVertexOnly`, `address_check`, `check_address`.
- Where the code differs from the audit note and the reports:
  - the compiled `ActMan.cpp` is Jet2's overlay `src/JSRF/Event/ActMan.cpp:1265-1268` (the note cites the decompiled
    file it replaces);
  - the device layer's patches are tested by `jet2/port/tests/device_cost/` (`tests/device/` tests the GXM renderer);
  - there is no PC null renderer: Task 5 checks on the Vita;
  - Task 5 also counts the register read (below c96), which is what the follow-up depends on, beside a0's sign.
- Open: nothing to implement. C3's count of draws is inferred (Step 6 of Task 3 decides it).
