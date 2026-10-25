# The renderer library (0x0014D000-0x0016C000)

Spec M20, plan batch B2 (window 0x00154000-0x0015A000, layer 1 so far). The game's own wrapper over the XDK's Direct3D 8:
the render device at `[0x00265110]` (a COM-style object: every method is stdcall with the device as its first stack
argument), the primitive batches whose methods draw, the texture-stage modes and matrices, and the statistics block at
`[0x002650EC]` every draw adds to. Its functions reach the XDK by address and each other's virtual methods through the
guest-call registry (`game::guest`, spec M20-D2, D3); a row that reaches D3D is lockstep-only, checked by the hash
compare. The record draw `draw::draw_record` (0x00159650, the pilot) stays in the draw area.

| File | Contents |
|---|---|
| `render.h` | the globals, the structures the rows read, the declarations |
| `transform.cpp` | 0x00154250 (transpose a matrix), 0x00154360 (copy a transform transposed), 0x00154420 (the device's transform setter), 0x00154520 and 0x00154540 (two state forwarders) |
| `draw_calls.cpp` | the primitive batch: 0x00155B20 (stream source), 0x00155B40 (vertex shader), the draws 0x00155B80-0x00155E00 (strips, lists, quads, lines, points; all or n), 0x00155E30 (lock the vertex buffer), the indexed draws 0x00155EF0, 0x00155F40 (the stage meshes' draw: SetIndices, then DrawIndexedVertices of a triangle list), 0x00155F90, 0x00155FE0, and 0x00156030 (an index buffer word) |
| `vertex_constants.cpp` | spec M22-R7: 0x0014DB70 (the vertex shader constant dispatcher) with the helpers only it calls (0x0014DA30, 0x0014DB40, 0x00186950, 0x00186990), as one C++ chain |
| `frustum.cpp` | 0x00153B70 and 0x00153C50 (the view-frustum sphere tests) |
| `device_state.cpp` | 0x0014FDE0 (texture by table index), 0x00150170 (sampler address modes), 0x001542A0 (get a transform), 0x0014D9F0 and 0x0014DA20 (shader record) |
| `keyframes.cpp` | 0x0015F3D0, 0x0015F3F0, 0x0015F4A0, 0x0015F4C0 (the keyframe cursor and its blend) |
| `object_calls.cpp` | 0x0016B720 and 0x00169F50 (virtual-dispatch loops; the second has no row, see render.inc) |
| `stage.cpp` | the texture stage modes and matrices: 0x00159700, 0x00159860, 0x00159890 |

Spec M22-R7 switched the rows of this area back on as one chain with the files above (a call inside the chain is a C++ call); the device decides whether they stay (R7 in the M22 spec).

Not decompiled yet: the rest of the window's 139 closable functions and the other windows of the source file
(0x0014D000-0x00154000 and 0x0015A000-0x0016C000, plan batches B1 and B3). The batch was stopped on 2026-10-21 when the
work turned to moving draw production off the game thread (plan "Waves"); its rows are unit-tested
(`tests/game/test_render_*.cpp`) and checked by the hash compare.
