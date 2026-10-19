# M6: Audio — Design

- **Date:** 2026-10-05
- **Status:** Implemented. The controller took the decisions under the user's standing instruction to finish the project autonomously. The work ran inline (AGENTS "How work is organised"). The hand check is `docs/superpowers/notes/2026-10-05-m6-hand-check.md`.
- **Parent spec:** the umbrella `2026-10-01-jsrf-decomp-architecture-design.md`.
  - Milestone M6 "Audio" (§11): *music and SFX play correctly, and lockstep still holds.*
  - §8 sketches `xdsound`: a float mixer at 48 kHz, PCM and Xbox ADPCM decoders, mixbins, 3D and I3DL2, the mixer in the xplat audio callback, and a virtual audio clock in replay mode.
- **Starting point:** M5 is merged. `xdsound` is silent but keeps time (spec M3a §4.4).
  - Every buffer has real memory, or the game's memory after `SetBufferData`.
  - Its play cursor is computed from kernel interrupt time: the virtual clock in deterministic mode (M4b-D4).
  - Nothing is mixed or heard.

---

## 1. Census and exit criteria

**Census (2026-10-05).** One paced 100 s run of `new_game.txt` from a warm snapshot, through boot, the title, New Game and the GG's Garage, with temporary logging (not committed).

- **Buffers:** 384 created.
  - 337 are Xbox ADPCM (`wFormatTag` 0x0069, 36-byte blocks per channel): 327 mono and 10 stereo, all at 22050 Hz.
  - 42 are 16-bit PCM mono at 22050 Hz.
  - Almost all play from the game's memory through `SetBufferData`: the sound wrapper `FUN_0016C6A0` loads sound banks.
  - 266 have `DSBCAPS_CTRL3D` (0x10).
- **Music:** CRI's ADX layer (0x00141434) decodes into 4 streaming buffers, 16-bit PCM stereo at 44100 Hz, 64 KiB each. Only the first one played.
  - **Refill pattern:** at every vblank CRI locks exactly the region the play cursor passed since its last refill: offset = the previous cursor rounded down to 64 bytes, about 2,900 bytes. It fills that region with audio a whole buffer (about 370 ms) ahead.
  - So the data just *ahead* of the cursor is always valid, and the data just *behind* it is being overwritten.
- **Calls:**
  - Volumes in millibels (−9990 for silence at creation, −440 for the music).
  - `SetFrequency(44100)` on the music.
  - `SetHeadroom(0)`.
  - Buffer and listener 3D positions.
  - 71 `SetI3DL2Listener` calls, all with lRoom = −10000, which turns the reverb off.
  - No `SetMixBins`, `SetLFO`, `SetEG` or `SetFilter` call, and no mixbins at creation.

**Exit criteria.**

1. **Music and SFX are mixed and heard.** xdsound mixes every playing buffer into 48 kHz stereo and sends it to the host's default audio device. For each buffer it applies:
   - 16-bit and 8-bit PCM, mono or stereo, and Xbox ADPCM, mono or stereo;
   - the volume, the frequency, looping and the loop region, and one-shot ends;
   - 3D distance attenuation and a stereo balance for `CTRL3D` buffers.
2. **A CPU-only, unit-tested mixer core.** Every rule in §2 has hand-worked unit tests: the ADPCM decoder, resampling, volume, the loop arithmetic, the 3D model and the mix clock.
3. **The audio dump.** `--audio-dump <file.wav>` writes the mixed output to a WAV file. It must be outside the repository: it holds the game's sound (AGENTS rule 3).
4. **Golden audio.** `integration_audio` (new ctest) makes a deterministic unpaced run of `new_game.txt` with `--audio-dump`, and requires:
   - the WAV covers the run;
   - music is present at the title: the RMS of the title window is above −40 dBFS;
   - the run's loudness envelope matches `tests/golden/audio_envelope.txt` within ±1.5 dB per window. The envelope is the RMS of every 500 ms in dB, rounded to 0.1 dB.

   The golden file holds loudness numbers only, no audio (M6-D8).
5. **Lockstep still holds.** `integration_lockstep` passes with the mixer running.
6. **Hand check:** `docs/superpowers/notes/2026-10-05-m6-hand-check.md`.
   - A spectrogram of the dump, rendered outside the repository and described in words.
   - The music's tempo and stereo field, and SFX onsets that line up with the garage talk.
   - A person listening to a live run is still pending, as for M4a.
7. **Builds and docs.** All presets build warning-free and every test passes. README is updated (options, log lines, status), as are AGENTS (audio rules) and the umbrella status.

**Out of scope:**
- I3DL2 reverb: the census shows only lRoom = −10000. xdsound warns once when a listener sets a louder room.
- `SetLFO`, `SetEG`, `SetFilter` and per-buffer I3DL2 sources: none were called. They warn once when called with anything but the defaults.
- Doppler and cones.
- Mixbin routing beyond stereo: the game sets none, and output is stereo.
- 5.1 output.
- `IDirectSoundStream`: never called.

## 2. Decisions

| # | Decision | Rationale |
|---|---|---|
| M6-D1 | **The mixer core is pure C++ in `libs/xdsound`, separate from the API layer.** A `Voice` holds what the core needs: a pointer to the data, the format, the cursor state, volume, frequency, loops and the 3D parameters. `mix(voices, frames, out)` renders float stereo. The API functions update voices under the API lock. The mixer reads a snapshot under its own leaf lock, the *mixer lock*. The only lock order is API lock → mixer lock. | Testable without a kernel or a device. The core reads only bytes and parameters. |
| M6-D2 | **The mix clock is a kernel timer.** xdsound arms a periodic `KTIMER` + `KDPC` every 10 ms of kernel time, as the vblank source does. Each DPC reads `KeQueryInterruptTime`, renders the output frames between the previous tick and this one (48 kHz, fractional frames carried), and passes them on to the output (D7). The clock runs whenever the host configured audio, which jsrf.exe always does, even when muted and without a dump; a tick with no output renders nothing. So a run has the same kernel timers with or without sound, and a muted replay matches a recording made with sound. A tick allocates nothing (amended 2026-10-18): it renders in blocks of 480 frames through a fixed scratch into sample storage sized for the longest tick (1 s) when the host sets the outputs, and still writes each tick once. | In deterministic mode kernel time is the virtual clock and the timer fires at the same virtual times in every run, so the mixed audio is a function of the input, and the dump can be golden. In normal mode it is host time, the same clock the play cursors already follow. The DPC is host code: no guest call, no guest write. It runs at DISPATCH_LEVEL on the timer/DPC thread, where an allocation can fail on a full heap or wait on the allocator's lock: a cold-cache GLES2 run on the Vita (2026-10-18) died in the tick's `operator new` after a runtime shader compile had filled the newlib heap. Every frame is a function of its index (D1), so the blocks give exactly the samples one render call gives. The xplat audio callback stays a plain consumer (unlike umbrella §8, which ran the mixer in it): mixing there would read the clock from a foreign thread, and a virtual-clock read advances the clock (M4b-D4). |
| M6-D3 | **A stream is read 30 ms ahead of its play cursor; any other buffer at its cursor.** A *stream* is a buffer created with its own memory, which the game refills through Lock while it plays: CRI's rings (0x00141434) and the game's streamer (0x00170F8E, `dwBufferBytes` = 2 × [obj+0x120]). The tick at time T renders a stream from cursor(T_prev) + lead to cursor(T) + lead, converted to frames at the voice's rate. A buffer playing sound-bank memory given by `SetBufferData` is read at its cursor, so nothing of its start is lost. A one-shot is silent past its end, and a looping voice wraps at its loop region exactly as `update()` does. | CRI refills the region the cursor has just passed (census), so reading a stream behind its cursor would read the next loop's audio. 30 ms is more than one tick plus a vblank, and far less than the 370 ms of valid data; a stream loses its first 30 ms when it starts (it starts on prefilled data). The final review found that a lead on every voice cut the first 20–30 ms of every effect: the wrapper plays bank voices with DSBPLAY_LOOPING (0x0016D213, 0x0016F6CC), so a one-shot rule would not help. The game's cursors are unchanged, so lockstep is unaffected. |
| M6-D4 | **Formats:** 16-bit PCM, 8-bit PCM (unsigned), and Xbox ADPCM (0x0069), each mono or stereo. Any other format is skipped as silence, with a `warn_once`. **Xbox ADPCM, per channel:** a 36-byte block holds a 4-byte header (int16 predictor, int8 step index, 1 reserved byte) and 32 bytes of nibbles. It decodes to **64 samples**: the header sample, then 63 nibbles, low nibble first, with IMA step and index tables, the index clamped to 0–88 and the sample to int16. The block's last nibble is unused. Stereo blocks are 72 bytes: the two headers, then 4-byte nibble groups alternating left and right. | The census formats. The layout and the 64 samples per block follow vgmstream's `decode_xbox_ima`. They agree with the 12403 bytes per second the game reports for 22050 Hz (22050 × 36 / 64). |
| M6-D5 | **Resampling is linear,** from the voice's rate (the format's `nSamplesPerSec`, or `SetFrequency`'s) to 48000 Hz. Each output frame's position is computed from the clock (D2), so nothing is carried between ticks. | Umbrella §8 ("linear first"). Exact and cheap. |
| M6-D6 | **Gain:** volume and headroom are millibels, gain = 10^((volume − headroom) / 2000), and −10000 or below is silence. A buffer's headroom starts at **600** unless it was created with `CTRL3D` (0x10), `MIXIN` (0x2000) or `FXIN` (0x80000), which start at 0 (the voice-settings init `FUN_001A062A`; final review I2). Only CRI's music calls `SetHeadroom`, with 0 (0x00141459). A mono voice goes to both channels at that gain, a stereo voice to left and right. **3D voices** (`CTRL3D`, mode not DISABLE), after the D3D model: <br>- distance attenuation (minDist / clamp(d, minDist, maxDist))^(buffer rolloff × listener rolloff), so 1 inside minDist and constant past maxDist; <br>- a stereo balance from x / d, the source's direction along the listener's right axis (top × front; a HEADRELATIVE source is already in that frame): the far channel is scaled by 1 − \|x / d\| and the near one stays at 1, so a source ahead plays at a 2D voice's level; <br>- deferred settings (dwApply = DS3D_DEFERRED) wait for `CommitDeferredSettings`. <br>The defaults are minDist 1, maxDist 1e9 and rolloff 1. The output is clamped to [−1, 1]. | The XDK's units. No mixbins are set, so the stereo pair is the default routing. |
| M6-D7 | **Output** goes through a new xplat audio API: `xplat_audio_open(rate, channels)`, `xplat_audio_queue(frames)`, `xplat_audio_queued_frames()`. It sits on an SDL3 audio stream, s16 stereo at 48 kHz. <br>- The device starts with 50 ms of silence queued, so the first ticks do not underrun it. <br>- A tick queues its frames unless the device already holds more than 150 ms; then that tick's frames are not queued, which happens in an unpaced run. <br>- The WAV dump is written once a second without forcing it to disk, which only the exit's flush does. The flush waits up to 250 ms for a tick in progress. <br>- Without an audio device, or with `--mute`, the mixer still runs and the dump still works. <br>- The log says `audio: <device name>, 48000 Hz stereo`, `audio: muted` or `audio: no device (<SDL error>); silent`. | The integration tests run with `--mute`: nothing plays during ctest, and the golden dump does not depend on a device. |
| M6-D8 | **Golden audio is a loudness envelope only:** the RMS of every 500 ms of the dump in dB, one value per line, compared within ±1.5 dB. | Like M5-D6, no game data is committed. The numbers can't be turned back into the sound, yet they move when a voice goes missing, plays at the wrong rate, or the gain or a decoder is wrong. |
| M6-D9 | **The mixer is never guest-visible.** It reads buffer bytes and API-set parameters, and writes host memory only. A voice's `GetStatus`/`GetCurrentPosition` keep their clock-based answers. | Lockstep (M4b) must not change. |

## 3. Verification

- **Unit, `tests/xdsound/`:**
  - the ADPCM decoder on hand-made blocks: header sample, nibble order, step and index updates, clamps, and stereo interleave;
  - PCM8, PCM16, mono and stereo reads;
  - linear resampling on ramps;
  - gain from millibels and headroom, and silence;
  - loop and loop-region wrapping, and one-shot ends with the lead;
  - 3D attenuation and pan;
  - deferred settings;
  - the mix clock: fractional frames, and a tick that renders exactly the frames of its interval;
  - the output queue limit.
- **xplat:** a unit test opens the SDL dummy audio driver (`SDL_AUDIO_DRIVER=dummy`), queues frames and reads the queued count.
- **Integration:**
  - `integration_audio` (criterion 4);
  - `integration_lockstep` (criterion 5);
  - the integration tests pass `--mute`.

## 4. Execution order

1. The mixer core: formats, ADPCM, resampling, gain, loops and the lead, each test first.
2. 3D and the deferred settings.
3. The voices behind the API, the mixer lock, the mix clock (KTIMER/DPC) and the dump writer.
4. xplat audio, the host options (`--mute`, `--audio-dump`) and the log lines.
5. `integration_audio` with the golden envelope; `--mute` in the other integration tests.
6. Hand check and docs.

## 5. Risks

| # | Risk | Mitigation |
|---|---|---|
| M6-R1 | The 64-sample ADPCM layout is wrong: the pitch would be off by 1.5%. | The music is PCM, so only SFX would be affected. The layout agrees with the byte rate the game reports, and the decoder is one function with tests. A comparison with reference audio is left to the person's listen. |
| M6-R2 | Mixing in the DPC is too slow for a debug build's pacing. | At most a few voices, 480 frames per tick. Profile; the voice loop is plain C++. |
| M6-R3 | Normal-mode device drift. | The 150 ms queue cap drops audio rather than growing latency; a slight drift is inaudible at that scale. |
