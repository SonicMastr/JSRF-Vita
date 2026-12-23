# M29e: the mixer keeps two results it computed again every 32 samples (implementation plan)

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or
> superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Jet2's mixer stops decoding a voice's current ADPCM block again in every 32-sample mix block and stops
calling `pow` for an unchanged pitch, with exactly the same sound.

**Architecture:** One small header of ours, `jet2/port/audio/voice_cache.h`, holds what a voice remembers: the source
bytes its decoded block came from, and the step of its last pitch register. Three anchored edits in the port's list
for Jet2's `host/sound.cpp` (`jet2/port/audio/sound_patches.py`) use it.

**Tech stack:** C++17 (header only, doctest in WSL with GCC, 64-bit and 32-bit), Python 3 for the edit list.

**Spec:** the audit note `docs/superpowers/notes/2026-12-23-m30-cache-neon-gpu-audit.md`, rows 11 and 12. There is no
separate design document: the two changes are described completely below.

## Global constraints

- **Nothing of Jet2 is copied into this repository.** Jet2 (`/mnt/c/Users/jaylo/jsrf-ref/Jet2`, HEAD 837fa76) has no
  licence file. We hold only our own files and anchored text edits (a short anchor of Jet2's text plus our inserted
  text). Never modify the clone. A test that needs Jet2's text reads the clone at run time and keeps it in memory.
- **Exactness.** The mixer's output must be bit for bit what it is today. Both changes only skip work whose result is
  already held: a decode of the same bytes, a `pow` of the same register.
- Human-readable code, a short comment on anything not obvious with its reason. Warning-free with
  `-Wall -Wextra -Werror`.
- Test first. One commit. `Co-Authored-By: Claude Sonnet 5.6 <noreply@anthropic.com>`. Never `git add -A`. Pass
  `-c diff.ignoreSubmodules=all` to git; never `git stash`. LF line endings.
- Do not run the whole port build. No devkit. Install nothing.

## What the mixer does today (Jet2 `host/sound.cpp`, read in the clone)

- `MixVoice` runs once a voice for every mix block of 32 output samples (`FRAME`), 1,500 times a second.
- Its fourth line is `b.block = -1;  // the data may have been written since`: the game may have refilled the buffer
  between two mix blocks, so the decoded ADPCM block (`b.decoded`, 64 samples, from 36 bytes a channel) is thrown
  away. `Sample` then calls `DecodeBlock` for the block the resampler is in. A 22 kHz voice takes about 15 source
  samples a mix block, so each block is decoded four or five times.
- Its fifth line is `double step = pow(2.0, b.pitchRegister / 4096.0);`: one `pow` a voice a mix block, for a
  register that changes only when the game sets a pitch or a 3D calculation runs.

`DecodeBlock`'s result is a function of the block's source bytes and the channel count only (read it: the predictor
and index come from the block's own header). `b.pitchRegister` is clamped to -0x7FFF to 0x1FFF.

## Task 1: the header, the edits, the tests

**Files:**
- Create: `jet2/port/audio/voice_cache.h`
- Modify: `jet2/port/audio/sound_patches.py`
- Test: `jet2/port/tests/audio/test_voice_cache.cpp` (add it to `tests` in `jet2/port/tests/audio/run.sh`),
  `jet2/port/tests/audio/test_sound_patches.py` (run by `run.sh` when the clone is there)

**`voice_cache.h`** (namespace `jet2audio`, header only, no include of Jet2's):

```cpp
// The source bytes a voice's decoded ADPCM block came from. A block is 36 bytes a channel; the decoder reads one or
// two channels' worth interleaved, so mono and stereo (36 and 72 bytes) are kept and anything else never is.
struct DecodedFrom {
    static constexpr uint32_t kBlockBytes = 36;
    uint8_t bytes[2 * kBlockBytes];
    uint32_t size = 0;                      // 0: nothing kept

    // DecodeBlock calls this with the block's first byte.
    void remember(const uint8_t* source, uint32_t channels);

    // True when block `block` of a buffer of `data_bytes` bytes with `channels` channels still holds exactly the bytes
    // remembered, so the decoded samples are still right. False for no block (-1), no data, a block past the data's
    // end, another channel count, or any differing byte.
    bool still(const uint8_t* data, uint32_t data_bytes, long long block, uint32_t channels) const;
};

// 2^(register / 4096), the frames of its own a voice takes for one of the output, for the last register asked.
struct PitchStep {
    long reg = 0x7FFFFFFF;                  // no register has this value: it is clamped to -0x7FFF..0x1FFF
    double step = 0.0;
    double of(long pitch_register);         // the same expression as Jet2's: pow(2.0, pitch_register / 4096.0)
};
```

`still` compares with `memcmp`. `remember` with more than two channels sets `size` to 0. `of` computes only when
`pitch_register != reg`.

**The edits** (append to `host_edits()` in `sound_patches.py`, each with its reason; anchors are Jet2's text and occur
once):

| # | Anchor | Becomes |
|---|---|---|
| 1 | the list's first entry inserts `#include "../audio/mixer_math.h"\n`: add `#include "../audio/voice_cache.h"\n` after that line in the same entry | |
| 2 | `\tlong long block = -1;\n\tSHORT decoded[64][2];\n` | the anchor, then `\tjet2audio::DecodedFrom decodedFrom;   // [jet2/port/audio] the bytes that block was decoded from\n\tjet2audio::PitchStep pitchStep;       // [jet2/port/audio] the step of the last pitch register\n` |
| 3 | `\tconst BYTE * source = b.data + (size_t)block * 36 * b.channels;\n\tint channels = b.channels > 2 ? 2 : b.channels;\n` | the anchor, then `\tb.decodedFrom.remember(source, b.channels);\n` |
| 4 | `\tb.block = -1;  // the data may have been written since\n\tdouble step = pow(2.0, b.pitchRegister / 4096.0);\n` | `\t// the data may have been written since: [jet2/port/audio] the decoded block is kept while its bytes are the same\n\tif (!b.decodedFrom.still(b.data, b.bytes, b.block, b.channels)) b.block = -1;\n\tdouble step = b.pitchStep.of(b.pitchRegister);\n` |

The compare happens where the reset happened, once a mix block, so a refill between two mix blocks is seen exactly
as before. The other `pow` of the register (in the play cursor's read-ahead, about line 1865) is called by the game,
not the mixer: leave it.

- [ ] **Step 1: tests first.**
  `test_voice_cache.cpp` (doctest):
  1. after `remember(source, 1)`, `still(data, bytes, block, 1)` is true for the block the bytes are at;
  2. one byte of the block changed (the first, the last, one in the middle, in turn): false;
  3. a byte changed just before and just after the block: still true;
  4. `block` -1: false; `data` null: false; a block whose end is past `data_bytes` by one byte: false, ending exactly
     at `data_bytes`: true;
  5. remembered with 2 channels, asked with 1 (and the reverse): false;
  6. `remember(source, 3)`: nothing kept, `still` false;
  7. stereo: 72 bytes compared (a change in byte 71 is seen);
  8. `PitchStep::of(r)` equals `pow(2.0, r / 4096.0)` bit for bit (`memcmp` of the doubles) for every register from
     -0x7FFF to 0x1FFF in steps of 37, asked twice each, and for 0 as the very first call;
  9. `of` does not compute again for the same register (count through a second `PitchStep` whose `step` the test
     overwrites after the first call: the second call returns the overwritten value).
  `test_sound_patches.py` (`python3 -m unittest`; skipped with a message without the clone): load the clone's
  `host/sound.cpp` into memory, apply `edits.BUILD_HOST_EDITS` entries for `sound.cpp` and then
  `sound_patches.host_edits()` as `jet2/port/device/check_patches.py`'s `apply` does (every anchor's count must
  match, for the whole list, not only the new entries); then assert on the result: `DecodeBlock`'s body calls
  `remember` once; `MixVoice`'s body has no `b.block = -1` and no `pow(2.0, b.pitchRegister`, and has one
  `decodedFrom.still(` and one `pitchStep.of(`; the struct has both fields; the read-ahead's `pow` is still there.
- [ ] **Step 2:** `JET2=/mnt/c/Users/jaylo/jsrf-ref/Jet2 bash jet2/port/tests/audio/run.sh`: the new tests fail (no
  header, no edits).
- [ ] **Step 3:** write the header and the edits.
- [ ] **Step 4:** run again: everything passes, 64-bit and 32-bit, and the Vita compile step still passes (add the
  header to whatever that step compiles if it lists files).
- [ ] **Step 5:** commit (`jet2 port: the mixer keeps a voice's decoded block and its pitch step`).

## After the task (main session)

Merge, build with the next whole build, and on the device read the mixer thread's time from the next Razor capture
against capture g2's. Listen for nothing: the output is the same by construction, and the unit tests hold the two
facts it rests on.
