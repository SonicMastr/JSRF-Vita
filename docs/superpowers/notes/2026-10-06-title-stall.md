# An intermittent stall at the title (2026-10-06)

Seen once, in the M7 pre-merge debug suite (`integration_input`, boot 0 of 7: `new_game.txt`, `--mute`,
`--run-for 75`, normal mode). No cause is known yet; this note keeps the evidence.

## What the log shows

- Normal progress up to the title: the 600-frame pacing lines at 10.8, 20.8, 30.8 and 40.9 s read 59.6 to 60 fps.
- The title BGM `title.adx` is opened at 36.4 s, its first read is made by the CRI streaming thread, and the
  `SaveMeta.xbx` probe and the first Begin/End follow at 36.8 s, as in every healthy boot.
- The last lines are a texgen warning at 40.0 s, the 600-frame draw count at 40.85 s and `frame 2401` at 40.87 s.
- Then no thread logs anything (no file I/O, no frame, no warning) until `--run-for` ends the process at 75.8 s with
  exit code 0. The render loop therefore kept running (it checks the deadline), and the game's threads made no
  visible progress. The log is complete: `end_process` flushes it.

## What did not reproduce it

Twelve more boots of the same command with the same debug build (a script that watched CPU time and log gaps, ready
to attach `cdb` and dump every thread's stack) ran normally: longest log gap 10.5 s, exit code 0 each.

## Next step

A normal-mode stall watchdog that writes a minidump and every thread's stack when no frame has been presented for
several seconds, so the next occurrence can be diagnosed (planned with M8, which needs long unattended runs anyway).
