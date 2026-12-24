"""A mesh of the stage drawn with one call of the port in place of the three calls for its buffers (spec m48;
calls/entry_points.h jet2_draw_mesh). Read by build/edits.py as a patch list (config.PATCH_LISTS).

CBufferEntryList::DrawEntryRange draws about 1200 meshes a frame, each with SetStreamSource, SetIndices and
DrawIndexedVertices, whose look at the buffers' headers misses the cache. jet2_draw_mesh does what the three do and
keeps what they look up. It answers false for whatever it does not do (another thread, inline mode, a dynamic buffer,
JET2_M48_MESH_CALL off), and the game then makes its own calls. The vertex shader and the transform stay the game's own
calls, before it, as before. tests/game/test_mesh_draw.py runs the game's function both ways.
"""

CDRAW = 'MUSASHI/CDrawBuffer.cpp'
DECLARE = ('// [jet2/port/calls] the three calls of a mesh\'s buffers in one (spec m48)\n'
           'extern "C" bool jet2_draw_mesh(void * vertices, void * indices, DWORD stride, DWORD type, UINT count,\n'
           '                               UINT firstIndex);\n\n')
SIGNATURE = 'void __stdcall CBufferEntryList::DrawEntryRange(BufferEntry * entry, DWORD triangles, DWORD firstIndex) {\n'
HEAD = ('\tg_drawGraphics->setTransform(6, (D3DMATRIX *)-1);\n'
        '\tCVertexBuffer * buffer = entry->buffer;\n')
CALLS = ('\tif (entry->flags & 1) {\n'
         '\t\tbuffer->SelectVertexShader();\n'
         '\t\tbuffer->SetStreamSource(0);\n'
         '\t\tbuffer->DrawIndexedTriangleStrip(triangles, firstIndex);\n'
         '\t} else {\n'
         '\t\tbuffer->SelectVertexShader();\n'
         '\t\tbuffer->SetStreamSource(0);\n'
         '\t\tbuffer->DrawIndexedTriangleList(triangles, firstIndex);\n'
         '\t}\n'
         '}\n')
# the game's counts and counters, as CBufferBase::DrawIndexedTriangleStrip and DrawIndexedTriangleList have them
ONE_CALL = ('\tconst bool jet2Strip = (entry->flags & 1) != 0;   // [jet2/port/game]\n'
            '\tbuffer->SelectVertexShader();\n'
            '\tif (jet2_draw_mesh(buffer->vertexBuffer, buffer->indexBuffer, buffer->vertexSize,\n'
            '\t                   jet2Strip ? D3DPT_TRIANGLESTRIP : D3DPT_TRIANGLELIST,\n'
            '\t                   jet2Strip ? triangles + 2 : triangles * 3, firstIndex)) {\n'
            '\t\tg_perfCounters->frameTriangleCnt += triangles;\n'
            '\t\tg_perfCounters->drawCallCount++;\n'
            '\t\treturn;\n'
            '\t}\n')
OWN_CALLS = CALLS.replace('\t\tbuffer->SelectVertexShader();\n', '')   # selected above


def host_edits():
    return []


GAME_EDITS = [
    (CDRAW, SIGNATURE + HEAD + CALLS, DECLARE + SIGNATURE + HEAD + ONE_CALL + OWN_CALLS, 1,
     'the three calls of a mesh\'s buffers are one call of the port, when it takes them'),
]
