# Animation time

0x0005E030 moves an animation's frame position on by a step and keeps it in the animation's frames (spec M12). Its 258 callers pass an animation header (a signed 16-bit frame count at +2), a float frame position, the step and a mode.

| File | Functions |
|---|---|
| `motion.h` | `AnimationHeader`, the declaration |
| `frame.cpp` | `advance_frame` 0x0005E030 |

- Looping (mode 0) subtracts the frame count while the frame is at or past it, then adds it while the frame is below 0, and returns 0. Clamping (any other mode) holds the frame in [0, count - 1] and returns 1 when it clamped.
- It is x87 code: each sum is a double at 53-bit precision, rounded to a float where the original stores it, and every comparison keeps the x87's unordered outcome (spec M10-D4): a NaN frame is left alone. The constants 0.0 (0x001C43D0) and 1.0 (0x001C4578) are read from the XBE's data as the original reads them.
- A frame count of 0 or below would loop forever in the loop mode, as the original would.

The row is in `game/hybrid/src/rows/motion.cpp`; the unit tests are `tests/game/test_motion_frame.cpp`. That +2 holds the frame count is inferred from this function's use of it.
