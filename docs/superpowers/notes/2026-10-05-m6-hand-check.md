# M6 hand check (spec M6 §1 criterion 6)

> **After the final review** (I1, I2): sound-bank effects are now read at their cursor instead of 30 ms ahead, and 2D effects get their default 600 mB headroom. Both change the mix of the effects only. The numbers below are from the run before those fixes; the golden envelope was re-baselined after them (6 of 179 windows moved by more than 1.5 dB, at most 4.9 dB; two runs are again bit-identical). Clipping fell from 1083 samples to 627, now only at 42 s and 52 s.

**How it was run.**
- Build: win-x86-debug at commit 8e9e08e (the host's audio options), Windows 11.
- Run: a deterministic unpaced run of `tests/integration/inputs/new_game.txt` from a warm `--userdata` snapshot, `--run-for 90 --mute --audio-dump <scratch folder>\m6a.wav`.
- The dump stayed in a scratch folder outside the repository and is not committed (AGENTS rule 3). What it holds is described here in numbers and words.

**What was measured.**
- The executor (an AI agent) cannot listen. It read the WAV with numpy, rendered spectrograms to images outside the repository and looked at them, and computed loudness, stereo and tempo statistics.
- A second identical run gave a **bit-identical** dump (same SHA-256), so the mixer is a function of the deterministic run.

## Results

| Time in the run | What the dump holds |
|---|---|
| 0–36 s | Digital silence: the boot logos and the warning have no sound in this game. |
| 36–41 s | A sustained, tonal pad, the title's opening music: steady horizontal partials in the spectrogram, RMS −17.2 dBFS, left/right correlation 0.76. A short broadband burst at about 40.5 s, a loud effect on top of the music, is where 0.0125% of the run's samples clip (39–42 s). |
| 43–79 s | Rhythmic music: regular broadband transients (drum hits) with tonal content up to 20 kHz. Its onset autocorrelation gives a beat period of 0.570 s, **105 BPM**. RMS −19.4 dBFS, peaks near 0.51 of full scale (the music's own gain, −440 mB). The two channels share their rhythm (energy-envelope correlation 0.84) but not their waveform (correlation about 0, and lower at lags ±1–3 samples), which is a wide stereo mix, not an interleave error. A second clip at 52 s. |
| 79–90 s | A different texture after the scene changes into the GG's Garage: slower pulses (0.86 s, about 70 BPM), RMS −18.0 dBFS. |

**Why the pitch is right by construction.**
- **The music:** CRI's ADX layer refills its 44.1 kHz stereo ring exactly where the play cursor passed, and the cursor advances at the buffer's 44100 Hz. The mixer reads at the same clock rate, 30 ms ahead. A wrong rate would have starved or overrun CRI's refill, and none of that happened: the refill pattern of the census holds throughout.
- **The effects:** Xbox ADPCM decodes 64 frames per block. That agrees with the 12403 bytes per second the game itself reports for 22050 Hz (spec M6-D4, risk M6-R1).

## What was not checked

- **No person has listened to a live run** on a playback device, as for M4a's visual check. The device path is covered only by xplat's dummy-driver test.
- **No reference audio:** the dump has not been compared with the original game on an Xbox or in xemu.
- **The 3D sounds** of this run (4 positioned one-shots in the census) are too short and quiet to assess by ear in the statistics. Their gains are covered by unit tests.
- **The clipping:** 2D effects missing their default 600 mB headroom caused part of it (final review I2, fixed). 627 samples still clip (0.007%), at 42 s and 52 s, where an effect sounds over the music. Whether the Xbox mixes those moments with more headroom is not known: the game calls a DSOUND function at init (0x0019E4BC, with arguments shaped like SetMixBinHeadroom) that Ghidra does not decompile, and that xdsound does not model.
- **A SetFrequency or SetLoopRegion on a playing Xbox ADPCM buffer** rounds its cursor down to a whole 64-frame block (as M3a's cursor does), so up to 2.9 ms repeat (final review m4); left as it is.
- **Risk M6-R1's check** (a known effect's length against its cursor time) was not made. The 64-frame ADPCM block rests on the byte rate the game reports and on vgmstream.
