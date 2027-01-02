"""The changes the GXM device needs in Jet2's host/device.cpp and host/gpu.h, made on a copy (the build's
paths.host_patched); the user's clone is never written.

What they are for: the render thread's constant blocks are uncached memory, and copying up to 3.4 KB of constants for
every draw is most of a draw's cost. device.cpp knows when they can have changed, so it names their content with a
generation, a number in gpu::Draw, and the device copies a block only when the number changes (encode.h DrawInfo).

  vertex constants   made in Prepare from the registers, transforms, lights and material (all counted in s_gxmState by
                     their setters, which only count a real change) and from the viewport, the target's size, the
                     constant mode and the ambient colour (compared as they are used).
  pixel constants    made again only when PixelInputs differ: that test bumps the generation.
  0                  "unknown", which device.cpp's own small passes (memset draws) keep: always copied.

And for the kept meshes: the renderer stores their vertices in formats close to the game's (vertex_layout.h), so Watch
tells it the game's type of each attribute before CreateGeometry, and counts in s_geometryBytes what the renderer's
memory gave (gpu_gxm.h jet2_gxm_vertex_types and jet2_gxm_geometry_bytes). The mesh's topology goes with them, for
its runs (jet2_gxm_geometry_topology).

Each entry is (file of host/, text found exactly once, replacement). check_patches.py verifies them against the
clone at JET2_COMMIT. The entries are applied in order, after the port build's HOST_EDITS of the same files.
"""

from pathlib import Path

JET2_COMMIT = '837fa76'

MSAA = (Path(__file__).resolve().parent / 'msaa.h').as_posix()

_HELPERS = """static XMaterial s_material;
// [gxm] The state the vertex constants are made from, counted, and the generations handed to the renderer
// (jet2/port/gxm/device_patches.py). A setter that changes nothing leaves the count alone.
static uint32_t s_gxmState = 1, s_gxmVertexGeneration, s_gxmPixelGeneration;
// [gxm] and the generations of the draw's other parts, one count for all: no two contents get one number
static uint32_t s_gxmParts;
// [jet2/port/gxm] the renderer's (jet2/port/gxm/packets.h): the programmed vertex block, and the rows written into it
extern "C" void jet2_gxm_constant_block(const void * block, unsigned bytes, const unsigned * compared, unsigned count);
extern "C" void jet2_gxm_constant_rows(unsigned first, unsigned count);
// [jet2/port/gxm] the renderer's, around CreateGeometry (jet2/port/gxm/gpu_gxm.h); they do nothing without it
extern "C" void jet2_gxm_vertex_types(const unsigned char * types, unsigned attributes);
extern "C" unsigned jet2_gxm_geometry_bytes(unsigned float4_bytes);
extern "C" void jet2_gxm_geometry_topology(unsigned topology, unsigned attributes);
static void GxmSet(void * to, const void * from, size_t bytes) {
	if (memcmp(to, from, bytes)) {
		memcpy(to, from, bytes);
		s_gxmState++;
	}
}
"""

# Before Prepare's "if (!vertex)": the constants are complete there, whichever of the two kinds they are.
_VERTEX_GENERATION = """	// [gxm] the vertex constants' generation: it stands while all they are made from stands
	{
		struct GxmKey { uint32_t state, bytes, mode, fixed0, ambient, programmed; float head[16]; };
		static GxmKey last;
		GxmKey key = { s_gxmState, d.vertexConstantBytes, s_constantMode, fixed[0], rs[RS_AMBIENT], programmed, {} };
		memcpy(key.head, &head, sizeof key.head);   // screen, screenView, depthRange, reverse
		if (memcmp(&key, &last, sizeof key)) {
			last = key;
			s_gxmVertexGeneration++;
		}
		d.vertexConstantsGeneration = s_gxmVertexGeneration;
	}
	if (!vertex) return false;
"""

DEVICE_PATCHES = [
    # --- gpu.h: the two numbers at the end of gpu::Draw, and a macro that says they are there ---
    ('gpu.h', '\tUINT indexCount;\n};\n',
     '\tUINT indexCount;\n'
     '\t// [gxm] name the content of the constants above: the same non-zero number, the same bytes (0: unknown)\n'
     '\tuint32_t vertexConstantsGeneration, pixelConstantsGeneration;\n'
     '\t// [gxm] the same for the viewport and scissor, for the state (but its topology), blend factor and stencil\n'
     '\t// reference, and for each sampler\n'
     '\tuint32_t viewGeneration, stateGeneration, samplerGeneration[4];\n'
     '};\n'
     '#define JET2_GPU_CONSTANT_GENERATIONS 1\n'
     '#define JET2_GPU_PART_GENERATIONS 1\n'),
    # device.cpp includes xd3d.h, which includes gpu.h from its own folder: without a copy of xd3d.h beside the patched
    # gpu.h it would bring in the clone's gpu.h as well. The edit only makes the build copy the file.
    ('xd3d.h', '#include "gpu.h"\n',
     '#include "gpu.h"   // [gxm] the copy beside this one, with the constant generations\n'),

    # --- device.cpp: the counter and its setters ---
    ('device.cpp', 'static XMaterial s_material;\n', _HELPERS),
    ('device.cpp', 'for (int i = 0; i < 4; i++) s_material.Diffuse[i] = 1;',
     'for (int i = 0; i < 4; i++) s_material.Diffuse[i] = 1;\n\ts_gxmState++;'),
    ('device.cpp', 's_transforms[state] = *matrix;', 'GxmSet(&s_transforms[state], matrix, sizeof(XMatrix));'),
    ('device.cpp', 'memcpy(s_constants[first], data, count * 16);', 'GxmSet(s_constants[first], data, count * 16);'),
    ('device.cpp', 'if (index < 32) s_lights[index] = *light;',
     'if (index < 32) GxmSet(&s_lights[index], light, sizeof(XLight));'),
    ('device.cpp', 'if (index < 32) s_lightOn[index] = enable != 0;',
     'if (index < 32 && s_lightOn[index] != (enable != 0)) {\n'
     '\t\ts_lightOn[index] = enable != 0;\n'
     '\t\ts_gxmState++;\n'
     '\t}'),
    ('device.cpp', 's_material = *material;', 'GxmSet(&s_material, material, sizeof s_material);'),
    ('device.cpp', 'memcpy(s_constants[address], values.data(), values.size() * 4);',
     'GxmSet(s_constants[address], values.data(), values.size() * 4);'),
    ('device.cpp', 'memcpy(s_vertexData[3], white, 16);', 'GxmSet(s_vertexData[3], white, 16);'),
    ('device.cpp', 'memcpy(s_vertexData[4], black, 16);', 'GxmSet(s_vertexData[4], black, 16);'),
    ('device.cpp', 'memcpy(s_vertexData[7], white, 16);', 'GxmSet(s_vertexData[7], white, 16);'),
    ('device.cpp', 'memcpy(s_vertexData[8], black, 16);', 'GxmSet(s_vertexData[8], black, 16);'),
    # SetVertexData runs once a vertex in immediate mode: counted without comparing.
    ('device.cpp', 'v[0] = a; v[1] = b; v[2] = c; v[3] = d;', 'v[0] = a; v[1] = b; v[2] = c; v[3] = d;\n\ts_gxmState++;'),

    # --- device.cpp: the numbers into the draw ---
    ('device.cpp', '\tif (!vertex) return false;\n', _VERTEX_GENERATION),
    ('device.cpp', 'if (!made || memcmp(&now, &inputs, sizeof now)) {',
     'if (!made || memcmp(&now, &inputs, sizeof now)) {\n\t\ts_gxmPixelGeneration++;'),
    ('device.cpp', 'd.pixelConstantBytes = sizeof s_pixelConstants;',
     'd.pixelConstantBytes = sizeof s_pixelConstants;\n\td.pixelConstantsGeneration = s_gxmPixelGeneration;'),

    # --- device.cpp: Watch hands the kept mesh's vertex types to the renderer and counts what its memory gave ---
    ('device.cpp', '\te.geometry = g_gpu->CreateGeometry(',
     '\t{\n'
     '\t\t// [jet2/port/gxm] the game\'s type of each attribute of s_fetched: the mesh is stored in formats close to\n'
     '\t\t// them (jet2/port/gxm/vertex_layout.h)\n'
     '\t\tunsigned char types[16];\n'
     '\t\tfor (int i = 0; i < 16; i++) types[i] = CurrentLayout().slot[i].type;\n'
     '\t\tjet2_gxm_vertex_types(types, attributes);\n'
     '\t\tjet2_gxm_geometry_topology((unsigned)topology, attributes);   // for the runs (gxm/runs.h)\n'
     '\t}\n'
     '\te.geometry = g_gpu->CreateGeometry('),
    ('device.cpp', '\ts_geometryBytes += bytes;\n\te.bytes = bytes;\n',
     '\t// [jet2/port/gxm] what the geometry memory gave: the vertices may be stored smaller than float4s\n'
     '\te.bytes = jet2_gxm_geometry_bytes(bytes);\n\ts_geometryBytes += e.bytes;\n'),

    # --- device.cpp: which pictures of the scene have the samples of the setting (msaa.h) ---
    ('device.cpp', '#include "png.h"\n', f'#include "png.h"\n#include "{MSAA}"   // [jet2/port/gxm]\n'),
    ('device.cpp', 'if (t->hostWidth == s_backWidth && t->hostHeight == s_backHeight) t->samples = ',
     'if (t->wide && jet2gxm::picture_has_samples(t->hostWidth, t->hostHeight, s_backWidth, s_backHeight))\n'
     '\t\tt->samples = '),
]


def host_edits():
    """The same as entries of jet2/port/build/edits.py's HOST_EDITS: (file, text, replacement, occurrences, why)."""
    return [(name, old, new, 1, 'the numbers, vertex types and samples the GXM renderer needs')
            for name, old, new in DEVICE_PATCHES]
