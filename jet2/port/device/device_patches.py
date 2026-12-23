"""Jet2 changes its textures and kept geometry only when the game's memory changed; on the Vita nothing says when it
did, so host/textures.cpp hashes every texture every frame and host/device.cpp every kept draw's vertices and indices.
These edits make them ask jet2/port/device (hooks.h) instead. They are anchored on short, unique pieces of Jet2's text
at JET2_COMMIT; check_patches.py verifies each against a clone.

HOST_EDITS: (file of host/, text, replacement, occurrences, why), applied by jet2/port/build (edits.py) to copies of
the files. GAME_EDITS: the same for the shadow tree of the game (edits.py's PORT_EDITS)."""
from pathlib import Path

JET2_COMMIT = '837fa76'

HOOKS = (Path(__file__).resolve().parent / 'hooks.h').as_posix()
INCLUDE = f'#include "{HOOKS}"   // jet2/port/device\n'

DRAWS = ('void __stdcall D3DDevice_DrawVertices(DWORD type, UINT first, UINT count) {\n',
         'void __stdcall D3DDevice_DrawVerticesUP(DWORD type, UINT count, const BYTE * data, UINT stride) {\n',
         'void __stdcall D3DDevice_DrawIndexedVertices(DWORD type, UINT count, const WORD * indices) {\n',
         'void __stdcall D3DDevice_DrawIndexedVerticesUP(DWORD type, UINT count, const WORD * indices, const BYTE * '
         'data, UINT stride) {\n',
         'void __stdcall D3DDevice_End() {\n')


def before(file, anchor, text, why, count=1):
    return (file, anchor, text + anchor, count, why)


def after(file, anchor, text, why, count=1):
    return (file, anchor, anchor + text, count, why)


TEXTURES = [
    after('textures.cpp', '#include "skin.h"\n', INCLUDE, 'the hooks'),
    ('textures.cpp', 'void HostTextureMission() { s_newMission = true; }',
     'void HostTextureMission() { s_newMission = true; jet2::device::mission_loaded(); }', 1,
     "a mission's files were loaded: everything is hashed once again"),
    after('textures.cpp', 'void HostTextureTouched(size_t data) {\n\tg_textureEpoch++;\n',
          '\tjet2::device::written(data);   // its generation: no walk of the cache\n\treturn;\n',
          'the walk of the whole cache is not needed: the generation changed'),
    after('textures.cpp', 'unsigned used = 0;\n', '\tjet2::device::Verify verify;\n\tuint64_t sample = 0, fast = 0;\n',
          'when it was last hashed, four of its words, and the faster hash of its last turn'),
    ('textures.cpp', 'if (entry.checked != s_frame) {',
     'if (entry.checked != s_frame || entry.written != jet2::device::generation(texture->Data)) {', 1,
     'a write within the frame is seen by the next draw'),
    ('textures.cpp', 'int written = HostWatchChanged(data, bytes, entry.written);',
     'int written = jet2::device::tracker.texture_check(texture->Data, bytes, entry.written, entry.verify, '
     'jet2::device::sample_bytes(data, bytes), entry.sample, entry.texture != nullptr);', 1,
     'hashed only after a write, when a sampled word changed or at its verification turn'),
    ('textures.cpp', 'if (!entry.texture || written != 0) {',
     'if (jet2::device::texture_needs_hash(written, data, bytes, entry.fast, entry.texture != nullptr)) {', 1,
     "at a turn Jet2's hash is made only when the faster one moved"),
    ('textures.cpp', 'uint64_t hash = Hash(data, bytes, info.format);',
     'uint64_t hash;\n\t\t\t{\n\t\t\t\tjet2::device::HashScope hash_scope;\n\t\t\t\thash = Hash(data, bytes, '
     'info.format);\n\t\t\t}', 1, 'the time of texture hashing'),
    before('textures.cpp', 'if (!entry.texture || hash != entry.hash) {',
           'jet2::device::tracker.texture_hashed(written, texture->Data, entry.texture && hash != entry.hash, '
           'info.width, info.height, info.format);\n\t\t\t'
           'if (entry.texture && hash != entry.hash) g_textureEpoch++;   // no TextureMemo keeps the one released\n'
           '\t\t\t', 'a change no call announced is logged and demotes it'),
]

# Prepare asks HostGetTexture only when its memo of a texture is out of date: without a new one each frame, a texture
# set draw after draw would never be looked at again, so never verified.
MEMO = [
    after('device.cpp', '\tunsigned textureEpoch, targetEpoch;\n', '\tuint32_t frame;   // the frame it was looked up in\n',
          "a memo's age"),
    ('device.cpp', 'memo.textureEpoch != g_textureEpoch || memo.targetEpoch != s_targetEpoch) {',
     'memo.textureEpoch != g_textureEpoch || memo.targetEpoch != s_targetEpoch || memo.frame != jet2::device::frame()) {',
     1, 'each texture in use is looked at once a frame'),
    after('device.cpp', 'memo.targetEpoch = s_targetEpoch;', '\n\t\t\tmemo.frame = jet2::device::frame();', "the memo's frame"),
]

GEOMETRY = [
    after('device.cpp', '#include "png.h"\n', INCLUDE, 'the hooks'),
    ('device.cpp', 'HostWatchGeneration(indices, indexBytes)',
     'jet2::device::generation((uintptr_t)D3D__IndexData)', 2,
     "the indices' generation is their index buffer's (every indexed draw passes D3D__IndexData plus an offset)"),
    ('device.cpp', 'HostWatchGeneration(vertices, vertexBytes)',
     'jet2::device::generation(s_streams[0].buffer->Data)', 2, "the vertices' is their vertex buffer's"),
    ('device.cpp', 'sample != e.sample) {', 'sample != e.sample || jet2::device::tracker.geometry_due(e.verify)) {', 1,
     'and hashed at its verification turn'),
    before('device.cpp', 'if ((indices && HashBytes(',
           'jet2::device::tracker.geometry_hashed(indices ? indexBytes : 0, vertexBytes);\n\t\t', 'the bytes hashed'),
    before('device.cpp', 'Drop(e);\n\t\t\tChanged(e);\n',
           'jet2::device::tracker.geometry_changed(indexWritten != e.indexWritten || vertexWritten != '
           'e.vertexWritten, buffer->Data, stride, count, e.vertexCount, jet2::device::draw_caller);\n\t\t\t',
           'a change no call announced is logged and the buffer never kept again'),
    before('device.cpp', 'bool seen = false;', 'jet2::device::Verify verify;\n\t', 'when it was last hashed'),
    before('device.cpp', 'GeometryEntry & e = s_geometry[key];',
           'if (jet2::device::tracker.geometry_demoted(buffer->Data)) return false;\n\t', 'never kept again'),
    after('device.cpp', 'e.topology = (uint8_t)topology;', '\n\tjet2::device::tracker.geometry_started(e.verify);',
          'hashed just now'),
    before('device.cpp', 'uint64_t indexHash = indices ? HashBytes(',
           '// a buffer written since the last draw is not hashed: it cannot be kept this time\n\t'
           'if (jet2::device::tracker.geometry_written_since(indexWritten, vertexWritten, e.indexWritten, '
           'e.vertexWritten)) {\n\t\tif (e.seen) Changed(e);\n\t\treturn;\n\t}\n\t'
           'jet2::device::tracker.geometry_hashed(indices ? indexBytes : 0, vertexBytes);\n\t',
           'a streamed draw costs no hashing'),
    after('device.cpp', 'static uint64_t HashBytes(const void * data, size_t bytes) {\n',
          '\treturn jet2::device::timed_hash(data, bytes);\n', '32-bit NEON lanes instead of 64-bit multiplies'),
    after('device.cpp', 'static uint64_t Sample(const void * data, size_t bytes) {\n',
          '\treturn jet2::device::sample_bytes(data, bytes);\n', 'four words spread over the buffer'),
    before('device.cpp', 'uint64_t h = Mix(k.indices ^ Mix(k.vertices));',
           'return (size_t)jet2::device::hash_bytes(&k, sizeof k);\n\t\t', 'a 32-bit hash of the key'),
    ('device.cpp', '(768u << 20) ? 512 : 8192', '(24u << 20) ? 64 : 8192', 1,
     "the GXM renderer's geometry pool is 32 MiB, not a PC's video memory"),
    after('device.cpp', 'static void ContiguousFree(void * memory) {\n',
          '\tjet2::device::written((uintptr_t)memory);\n', 'memory that may be given out again'),
    before('device.cpp', '*data = (BYTE *)buffer->Data + offset;', 'jet2::device::written(buffer->Data);\n\t',
           'the game is about to write the vertex buffer'),
]

COUNTERS = [
    before('device.cpp', 'DrawPlaced(place, e.attributes,', 'jet2::device::kept_draw();\n\t', 'a kept draw'),
    after('device.cpp', 'static bool Prepare(uint16_t attributes, Place place, DrawRecord & r) {\n',
          '\tjet2::device::PrepareScope prepare_scope;\n', 'timing'),
    after('device.cpp', 'static uint16_t Fetch(UINT first, UINT count, const BYTE * up, UINT upStride) {\n',
          '\tjet2::device::FetchScope fetch_scope;\n', 'timing'),
    after('device.cpp', 's_fetched.resize((size_t)width * count);\n\tUINT at = 0;',
          '\n\tjet2::device::fetched((size_t)width * count * 4);', 'the attribute bytes converted'),
    after('device.cpp', '\tHostWatchFrame();\n', '\tjet2::device::frame_end();\n', 'the frame and its line'),
    *[after('device.cpp', draw, '\tjet2::device::DrawScope draw_scope(__builtin_return_address(0));\n',
            'a draw call: counted, timed, its caller kept') for draw in DRAWS],
]

HOST_EDITS = TEXTURES + MEMO + GEOMETRY + COUNTERS


def host_edits():
    """HOST_EDITS, as a module of the build's patch lists gives them."""
    return list(HOST_EDITS)

DECLARE = 'extern "C" void jet2_memory_written(const void *);   // jet2/port/device/hooks.cpp\n'

GAME_EDITS = [
    before('MUSASHI/DeviceCaps.cpp', 'HRESULT __stdcall CBufferBase::GetIndexData(', DECLARE, 'declare it'),
    after('MUSASHI/DeviceCaps.cpp', '*data = (WORD *)this->indexBuffer->Data;\n', '\tjet2_memory_written(*data);\n',
          'the game is about to write the index buffer'),
    before('MUSASHI/MGameGL.cpp', 'HRESULT CWrappedBuffer::WrapBuffers(', DECLARE, 'declare it'),
    after('MUSASHI/MGameGL.cpp', 'indexBuffer->Data = (size_t)desc->indexMemory;',
          '\n\t\t\tjet2_memory_written((const void *)desc->indexMemory);',
          'an index buffer over memory loaded from a file, which no D3D call announces'),
    after('MUSASHI/MGameGL.cpp', 'void __stdcall CTextureSurface::Unlock() {\n',
          '\tif (this->surface) jet2_memory_written(this->lockedBits);   // the swizzled texture is written below\n',
          'the lock of a swizzled texture writes it at the unlock'),
]
