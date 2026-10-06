# Drawing objects

The code of one source file at 0x00046xxx-0x0004A7A0, which uses the matrix stack: a class with vtable 0x001CAA8C, and after it the convex volume helpers (spec M12). What the class draws is not known yet, so its fields are named for their offsets and the values the constructor gives them.

| File | Functions |
|---|---|
| `draw.h` | `DrawObject` (0x74 bytes), `Volume` (six points, then six normals), the declarations |
| `draw_object.cpp` | `construct_draw_object` 0x00048100, `transform_volume` 0x0004A750 |

- `construct_draw_object` is the class's constructor (thiscall with no stack argument, bound as fastcall of the object). 25 callers allocate 0x74 bytes for one; four derived classes' constructors (0x0003D790, 0x00040540, 0x000416C0, 0x00069A30) call it first. It stores two thunks at +0x64 and +0x68 that call vtable slots 0x40 and 0x58 of the object at +0x04.
- `transform_volume` (cdecl) moves a volume by the current matrix: each point through 0x001BAB20 and each normal through 0x001BAC00 (`game/src/matrix/`).

The rows are in `game/hybrid/src/rows/draw.cpp` (footprints from the templates); the unit tests are `tests/game/test_draw_object.cpp`.

## Not decompiled here

- 0x0004A6F0, the test of a point against a volume: the event batch decompiled it.
- The class's virtual methods (0x00047xxx-0x00048xxx) and its deleting destructor (0x0004A6C0): they call code that is not decompiled yet, or virtual methods.
