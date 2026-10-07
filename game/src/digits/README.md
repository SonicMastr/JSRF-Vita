# Decimal digits

0x001087D0 splits a number into one dword per decimal digit for the game's number displays (spec M12). It has no class: its 41 callers are the progress code (0x0003CE10) and the interface code at 0x000F8890-0x00110890.

| File | Functions |
|---|---|
| `digits.h` | The declaration |
| `digits.cpp` | `write_digits` 0x001087D0 |

`write_digits` (cdecl: value, count, digits, fill) fills the dwords with `fill`, then writes the digits from the last dword back until the value runs out or the dwords do; a value of 0 writes one 0. It returns `fill`, which REP STOSD leaves in EAX. Every caller pushes a count of 2, 3, 4, 7 or 8; a count of 0 would write before the dwords, so that path calls `game::unreachable`.

The row is in `game/hybrid/src/rows/digits.cpp`, its footprint in `footprints_support.cpp`; the unit tests are `tests/game/test_digits_write.cpp`.
