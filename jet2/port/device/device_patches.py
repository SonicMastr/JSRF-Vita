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
# The renderer's routines that host/textures.cpp's creation calls.
GXM = Path(__file__).resolve().parents[1] / 'gxm'
TEXTURE_INCLUDES = (f'#include <memory>\n'
                    f'#include "{(GXM / "create_times.h").as_posix()}"   // [jet2/port/gxm]\n'
                    f'#include "{(GXM / "xbox_texels.h").as_posix()}"   // [jet2/port/gxm]\n')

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
     'if (jet2::device::texture_needs_hash(written, data, bytes, entry.verify, entry.fast, entry.texture != nullptr)) {',
     1, "hashed here only when new, written or suspected: a turn goes to the worker"),
    # Jet2's 64-bit hash names HD replacements and dumps; without them it only says whether the memory changed, and
    # hash_bytes (four 32-bit lanes) says that several times faster. It is then also the next turns' reference.
    ('textures.cpp', 'uint64_t hash = Hash(data, bytes, info.format);',
     'static const bool named = !Replacements().empty() || getenv("JSRF_TEXDUMP");\n\t\t\tuint64_t hash;\n'
     '\t\t\t{\n\t\t\t\tjet2::device::HashScope hash_scope;\n'
     '\t\t\t\thash = named ? Hash(data, bytes, info.format) : jet2::device::hash_bytes(data, bytes);\n\t\t\t}\n'
     '\t\t\tif (!named) entry.fast = hash;', 1, 'the faster hash where no name is needed'),
    ('textures.cpp', 'bool made = entry.hd || Create(info, data, entry);',
     'bool made;\n\t\t\t\t{\n\t\t\t\t\tjet2::device::CreateScope create_scope;\n'
     '\t\t\t\t\tmade = entry.hd || Create(info, data, entry);\n\t\t\t\t}', 1, 'the time of texture creation'),
    before('textures.cpp', 'if (!entry.texture || hash != entry.hash) {',
           'jet2::device::tracker.texture_hashed(written, texture->Data, entry.texture && hash != entry.hash, '
           'info.width, info.height, info.format);\n\t\t\t'
           'if (entry.texture && hash != entry.hash) g_textureEpoch++;   // no TextureMemo keeps the one released\n'
           '\t\t\t', 'a change no call announced is logged and demotes it'),
    # Creating a texture is what the game waits for at a scene's first draw. Its parts are timed (gxm/create_times.h),
    # and a swizzled level of the common formats is converted in one pass into memory that nothing zeroes first
    # (gxm/xbox_texels.h), where Jet2 unswizzles into one zeroed buffer and converts into another.
    after('textures.cpp', '#include "skin.h"\n' + INCLUDE, TEXTURE_INCLUDES, 'the creation times and the conversion'),
    after('textures.cpp', 'static bool Create(const XTextureInfo & info, const uint8_t * data, CacheEntry & entry) {\n',
          '\tconst uint64_t jet2_began = jet2::gxm::create_clock_us();   // [jet2/port/gxm] the creation log\n',
          'the unswizzle and convert are timed'),
    after('textures.cpp', 'std::vector<std::vector<uint8_t>> storage;\n',
          '\tstd::vector<std::unique_ptr<uint32_t[]>> converted;   // [jet2/port/gxm] levels converted in one pass\n',
          'the levels converted by our routine, kept until the texture is made'),
    ('textures.cpp', '\t\t\t} else {\n\t\t\t\tstd::vector<uint8_t> linear;\n',
     '\t\t\t} else if (!info.linear && depth == 1 && jet2gxm::xbox_swizzled_convertible(info.format, width, height)) {\n'
     '\t\t\t\t// [jet2/port/gxm] one pass, the same pixels, into memory that is not zeroed first: each is written\n'
     '\t\t\t\tconverted.emplace_back(new uint32_t[(size_t)width * height]);\n'
     '\t\t\t\tjet2gxm::convert_xbox_swizzled(info.format, source, width, height, converted.back().get());\n'
     '\t\t\t\tsub.data = converted.back().get();\n'
     '\t\t\t\tsub.rowPitch = width * 4;\n'
     '\t\t\t\tsub.slicePitch = width * height * 4;\n'
     '\t\t\t} else {\n'
     '\t\t\t\tstd::vector<uint8_t> linear;\n', 1, 'swizzled levels converted in one pass'),
    before('textures.cpp', 'entry.texture = g_gpu->CreateTexture(desc, initial.data());',
           'jet2::gxm::create_times().convert_us += jet2::gxm::create_clock_us() - jet2_began;   // [jet2/port/gxm]\n\t',
           'the time before the texture is made'),
]

# Prepare asks HostGetTexture only when its memo of a texture is out of date: without a new one each frame, a texture
# set draw after draw would never be looked at again, so never verified.
MEMO = [
    # 256 slots by address for a few hundred textures made the memos of most collide, so the lookup ran per draw
    ('device.cpp', 's_textureMemo[256];', 's_textureMemo[1024];', 1, 'fewer collisions'),
    ('device.cpp', 's_textureMemo[((size_t)t >> 4 ^ (size_t)t >> 12) & 255]',
     's_textureMemo[((size_t)t >> 4 ^ (size_t)t >> 12) & 1023]', 1, 'fewer collisions'),
    after('device.cpp', '\tunsigned textureEpoch, targetEpoch;\n', '\tuint32_t frame;   // the frame it was looked up in\n',
          "a memo's age"),
    ('device.cpp', 'memo.textureEpoch != g_textureEpoch || memo.targetEpoch != s_targetEpoch) {',
     'memo.textureEpoch != g_textureEpoch || memo.targetEpoch != s_targetEpoch || memo.frame != jet2::device::frame()) {',
     1, 'each texture in use is looked at once a frame'),
    after('device.cpp', 'memo.targetEpoch = s_targetEpoch;', '\n\t\t\tmemo.frame = jet2::device::frame();', "the memo's frame"),
]

# Watch, the draw of a geometry not kept yet. Jet2 hashes it in three frames and keeps it in the third (fourth here, as
# the first only saw that it was written); each of those frames converts all its vertices again, so the frames after a
# change of scene took 120 ms and 67 ms with no texture to make. The writes are announced here (generations.h), so the
# frame after one in which nothing was written is enough: the sampled words are compared, in case a write was not, and
# the hash is made once, for the verification.
KEEP_AT_SECOND_FRAME = """if (jet2::device::tracker.geometry_written_since(indexWritten, vertexWritten, e.indexWritten, e.vertexWritten)) {
		// [jet2/port] written since the last draw (or never drawn): it cannot be kept this frame
		if (e.seen) Changed(e);
		e.samples.take(vertices, vertexBytes, indices, indexBytes);
		e.seenFrame = s_drawFrame;
		return;
	}
	if (e.seenFrame == s_drawFrame || !s_keepRoom) return;
	if (!e.samples.same_at_every_place(vertices, vertexBytes, indices, indexBytes)) {
		jet2::device::tracker.geometry_changed(false, s_streams[0].buffer->Data, stride, count, vertexCount, jet2::device::draw_caller);
		Changed(e);
		return;
	}
	jet2::device::tracker.geometry_hashed(indices ? indexBytes : 0, vertexBytes);
	"""

GEOMETRY = [
    after('device.cpp', '#include "png.h"\n', INCLUDE, 'the hooks'),
    ('device.cpp', 'HostWatchGeneration(indices, indexBytes)',
     'jet2::device::generation((uintptr_t)D3D__IndexData)', 2,
     "the indices' generation is their index buffer's (every indexed draw passes D3D__IndexData plus an offset)"),
    ('device.cpp', 'HostWatchGeneration(vertices, vertexBytes)',
     'jet2::device::generation(s_streams[0].buffer->Data)', 2, "the vertices' is their vertex buffer's"),
    # The sample: one place of each buffer a use, in turn (geometry_sample.h), not Jet2's first and last eight bytes.
    ('device.cpp', 'uint64_t indexHash = 0, vertexHash = 0, sample = 0;',
     'uint64_t indexHash = 0, vertexHash = 0;\n\tjet2::device::GeometrySample samples;', 1,
     "the sampled words of the entry's buffers"),
    ('device.cpp',
     'uint64_t sample = Sample(vertices, vertexBytes) ^ (indices ? Sample(indices, indexBytes) * 3 : 0);\n\tif (',
     'const bool sampleSame = e.samples.same_at_next_place(vertices, vertexBytes, indices, indexBytes);\n\tif (', 1,
     'a kept draw reads one place of each buffer'),
    ('device.cpp', 'sample != e.sample) {',
     '!sampleSame || jet2::device::tracker.geometry_due(e.verify, { vertices, vertexBytes, e.vertexHash }, '
     '{ indices, indexBytes, e.indexHash }, buffer->Data)) {', 1,
     'and hashed when the worker found it changed (or at its turn without one)'),
    ('device.cpp', 'e.sample = sample;', 'e.samples.take(vertices, vertexBytes, indices, indexBytes);', 1,
     'hashed and found as it was kept: every place is read again'),
    ('device.cpp', 'e.sample = Sample(vertices, vertexBytes) ^ (indices ? Sample(indices, indexBytes) * 3 : 0);',
     'e.samples.take(vertices, vertexBytes, indices, indexBytes);', 1, 'and when the draw is kept'),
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
           KEEP_AT_SECOND_FRAME, 'a streamed draw costs no hashing, and one left alone is kept at its second frame'),
    ('device.cpp',
     '\tif (e.seen && indexHash == e.indexHash && vertexHash == e.vertexHash) {\n'
     '\t\tif (e.seenFrame != s_drawFrame && e.stable < 255) e.stable++;\n'
     '\t} else {\n'
     '\t\tif (e.seen) Changed(e);\n'
     '\t\te.indexHash = indexHash;\n'
     '\t\te.vertexHash = vertexHash;\n'
     '\t\te.seen = e.retry <= s_drawFrame;\n'
     '\t}\n'
     '\te.seenFrame = s_drawFrame;\n'
     '\tif (e.stable < 2 || !s_keepRoom) return;\n',
     '\te.indexHash = indexHash;\n\te.vertexHash = vertexHash;\n\te.seen = true;\n', 1,
     'the hashes are what the verification compares with (verify.h)'),
    after('device.cpp', 'static uint64_t HashBytes(const void * data, size_t bytes) {\n',
          '\treturn jet2::device::timed_hash(data, bytes);\n', '32-bit NEON lanes instead of 64-bit multiplies'),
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

# What else every draw pays for.
DRAW_PATH = [
    # the vertex program's object, asked for several times a draw under an SRW lock
    ('device.cpp', 'return (s_vertexHandle & 1) ? (VertexShaderObject *)HandleObject(s_vertexHandle - 1) : nullptr;',
     'static jet2::device::HandleMemo memo;\n\tif (!(s_vertexHandle & 1)) return nullptr;\n\t'
     'return (VertexShaderObject *)memo.find(jet2::device::handles, s_vertexHandle - 1, HandleObject);', 1,
     'looked up again only after a handle was forgotten or reused'),
    after('device.cpp', 's_handleFree.pop_back();', '\n\t\tjet2::device::handles.changed();', 'an index reused'),
    after('device.cpp', 's_handleFree.push_back(index);', '\n\t\tjet2::device::handles.changed();', 'a handle forgotten'),
    # the kept geometry's entry, looked up for every kept draw: libstdc++ divides by a prime to find the bucket and
    # hashes each node it passes again (recent.h)
    after('device.cpp', 'static std::unordered_map<GeometryKey, GeometryEntry, GeometryKeyHash> s_geometry;\n',
          'static jet2::device::Recent<decltype(s_geometry), 2048> s_recentGeometry;\n', 'its recent entries'),
    ('device.cpp', 'GeometryEntry & e = s_geometry[key];',
     'GeometryEntry & e = s_recentGeometry.of(s_geometry, key, GeometryKeyHash()(key));', 1, 'the recent entry'),
    before('device.cpp', 'for (auto it = s_geometry.begin(); it != s_geometry.end();) {',
           's_recentGeometry.forget();   // the sweep erases entries\n\t', 'no entry outlives its erasure'),
    # state blocks compared sixteen bytes at a time
    ('device.cpp', 'return !memcmp(this, &o, sizeof *this); }',
     'return !jet2::device::words_differ(this, &o, sizeof *this); }', 2,
     "the fixed pipeline's and the kept geometry's keys"),
    ('device.cpp', 'return !memcmp(words, o.words, sizeof words); }',
     'return !jet2::device::words_differ(words, o.words, sizeof words); }', 1, "the pixel shader map's compare"),
    ('device.cpp', 'if (lastShader && !memcmp(key, last.words, sizeof last.words)) return lastShader;',
     'if (lastShader && !jet2::device::words_differ(key, last.words, sizeof last.words)) return lastShader;', 1,
     'the pixel key of nearly every draw is the last one'),
    before('device.cpp', 'for (int i = 0; i < PIXEL_KEY_USED; i += 2) h = Mix(',
           'return (size_t)jet2::device::hash_bytes(k.words, sizeof k.words);\n\t\t', 'a 32-bit hash of the key'),
    # asked for at every draw, three times for a kept one: the test that says no is inline, the rest stays a call
    ('device.cpp', 'static bool Dumping() {\n',
     'static bool DumpingThisFrame();\n'
     'static inline __attribute__((always_inline)) bool Dumping() {\n'
     '\treturn (s_report || jet2::device::frame_dumps) && DumpingThisFrame();   // neither JSRF_DUMP nor a report: no\n'
     '}\n'
     'static bool DumpingThisFrame() {\n', 1, 'asked several times a draw'),
    # widescreen placement: the vertex program is run over a small draw's vertices only while they can still change
    # the answer (placement.h)
    before('device.cpp', 'static float c[192][4];\n\tXMatrix all;',
           'const XTextureInfo jet2_target = XDecodeTexture(s_renderTarget);\n'
           '\tconst bool jet2_stretchable = StateMayStretch(jet2_target, transformed);\n'
           '\tif (!jet2_stretchable && !(count <= 24 && TitleDraw())) return PLACE_MIDDLE;\n\t',
           'nothing but the middle possible'),
    after('device.cpp', 'bottom = std::max(bottom, y);',
          '\n\t\tif (!jet2_stretchable && jet2::device::on_picture(low, high, jet2_target.width)) return PLACE_MIDDLE;'
          '\n\t\tif (firstVertexOnly) return PLACE_UNKNOWN;   // PlaceFromFirstVertex fetched no second vertex',
          'on the picture, so the title screen does not move it'),
]

# The state half of the placement, asked by PlaceOf and by PlaceFromFirstVertex.
STATE_MAY_STRETCH = (
    '// Whether the state lets a draw be stretched or extended at all (jet2/port/device/placement.h may_stretch);\n'
    '// target: the render target.\n'
    'static bool StateMayStretch(const XTextureInfo & target, bool transformed) {\n'
    '\tconst bool textured = D3D__TextureState[0][TSS_COLOROP] > 1 && s_textures[0];\n'
    '\tbool scene = false;\n'
    '\tfor (int i = 0; textured && i < 4; i++)\n'
    '\t\tif (s_textures[i] && D3D__TextureState[i][TSS_COLOROP] > 1 && s_sceneTargets.count(s_textures[i]->Data)) '
    'scene = true;\n'
    '\tconst bool fullView = s_viewport.X == 0 && s_viewport.Y == 0 && s_viewport.Width >= target.width && '
    's_viewport.Height >= target.height;\n'
    '\treturn jet2::device::may_stretch(textured, scene, fullView, transformed, D3D__RenderState[RS_LIGHTING] != 0, '
    's_menu);\n'
    '}\n\n')

PLACE_FROM_FIRST_VERTEX = (
    '// PlaceQuick answers UNKNOWN for a title draw of at most 24 vertices only because the title may move it outward.\n'
    '// When its state cannot stretch it, PlaceOf leaves at its first vertex on the picture with PLACE_MIDDLE, whatever\n'
    '// the other vertices are. So one vertex is fetched: on the picture, the kept geometry is drawn in the middle (with\n'
    '// s_placeMove 0, as after the long way); off it, the draw goes the long way as before.\n'
    'static Place PlaceFromFirstVertex(UINT vertexCount, UINT firstVertex) {\n'
    '\tif (vertexCount > 24 || !TitleDraw()) return PLACE_UNKNOWN;\n'
    '\tconst bool transformed = !CurrentProgramObject() && (s_vertexHandle & 0xE) == 4;\n'
    '\tif (StateMayStretch(XDecodeTexture(s_renderTarget), transformed)) return PLACE_UNKNOWN;\n'
    '\treturn PlaceOf(Fetch(firstVertex, 1, nullptr, 0), vertexCount, true);\n'
    '}\n\n')

# PlaceOf's vertex program reads the game's constant table with c58 and c59 set for the viewport. They are written in
# place and put back (temporary_rows.h) instead of in a copy of all 192 registers made for every such draw. Only the
# game thread touches s_constants, and RunVertexProgram only reads it. These come after DRAW_PATH, one of whose edits
# is anchored on the line the first of these replaces.
# A title draw's kept geometry is drawn when its first vertex alone says where it goes (PlaceFromFirstVertex), which
# saves building it again every frame.
PLACEMENT = [
    ('device.cpp', 'static float c[192][4];\n\tXMatrix all;',
     'jet2::device::TemporaryRows viewportRows;   // of s_constants: put back at every return\n\tXMatrix all;', 1,
     'declared here, so that every return below restores the rows'),
    ('device.cpp', '\t\tmemcpy(c, s_constants, sizeof c);\n', '', 1, 'no copy of the constants'),
    ('device.cpp', 'memcpy(c[58], scale, 16);\n\t\t\tmemcpy(c[59], offset, 16);',
     'viewportRows.write(s_constants + 58, scale, offset);', 1, 'the two rows, saved first'),
    ('device.cpp', 'v, c, pos);', 'v, s_constants, pos);', 1, "the program reads the game's table"),
    # The run itself: the program cut down to its position and decoded once (position_program.h), built where the
    # game's words are stored, instead of RunVertexProgram decoding and running the whole program for every vertex.
    after('device.cpp', 'struct VertexShaderObject {\n\tVertexLayout layout;\n\tstd::vector<DWORD> program;\n',
          '\tjet2::device::PositionProgram position;   // [jet2/port] of program: what PlaceOf runs for a vertex\n',
          "a shader's position program"),
    after('device.cpp', 'shader->constantCount = ProgramConstantCount(shader->program.data(), length);',
          '\n\t\tshader->position.build((const uint32_t *)shader->program.data(), length);',
          'built once, with the shader'),
    ('device.cpp', 'RunVertexProgram(object->program.data(), (UINT)object->program.size() / 4, v, s_constants, pos);',
     'object->position.run(v, s_constants, pos);', 1, 'the position program, not the whole one'),
    ('device.cpp', 'static Place PlaceOf(uint16_t attributes, UINT count) {\n',
     STATE_MAY_STRETCH + 'static Place PlaceOf(uint16_t attributes, UINT count, bool firstVertexOnly = false) {\n', 1,
     'one rule for what the state allows, and one vertex can be asked about'),
    before('device.cpp', 'static bool DrawKept(DWORD type, UINT count, const WORD * indices, UINT first) {\n',
           PLACE_FROM_FIRST_VERTEX, "a title draw's place from one vertex"),
    ('device.cpp', 'Place place = PlaceQuick(e.vertexCount);\n\tif (place == PLACE_UNKNOWN) return false;',
     'Place place = PlaceQuick(e.vertexCount);\n'
     '\tif (place == PLACE_UNKNOWN) place = PlaceFromFirstVertex(e.vertexCount, first + e.low);\n'
     '\tif (place == PLACE_UNKNOWN) return false;', 1, "a title draw's kept geometry is drawn"),
]

# The view cull (view_cull.h, task M30o-V): a kept draw wholly outside the picture is left out. CullKept gives the
# test what Prepare would give the GPU for this draw (test_patched_device.py holds its lines to Prepare's), and does
# what DrawPlaced does besides the draw when the draw is left out. These come after PLACEMENT, which puts its helper in
# front of DrawKept too.
CULL_KEPT = (
    '// [jet2/port] A kept draw wholly outside the picture (jet2/port/device/view_cull.h): the way back to clip space is\n'
    "// the one Prepare will set (its wide, shift and half pixel, and the c58 and c59 it gives the GPU). A draw left out\n"
    '// still marks the scene as drawn to, as DrawPlaced does.\n'
    '[[gnu::noinline]] static jet2::device::CullAction CullKept(Place place, const GeometryEntry & e) {\n'
    '\tusing namespace jet2::device;\n'
    '\tconst uint64_t began = sampled ? now_us() : 0;\n'
    '\tconst Bound b = CurrentTargets();\n'
    '\tVertexShaderObject * object = CurrentProgramObject();\n'
    '\tCullDraw draw;\n'
    '\tif (object && !object->program.empty()) draw.program = &object->position;\n'
    '\tdraw.bounds = &e.bounds;\n'
    '\tdraw.constants = s_constants;\n'
    '\tdraw.vertex_data = s_vertexData;\n'
    '\tdraw.triangles = e.topology == gpu::TOPOLOGY_TRIANGLES || e.topology == gpu::TOPOLOGY_TRIANGLE_STRIP;\n'
    '\tdraw.whole_picture = place == PLACE_MIDDLE || place == PLACE_STRETCH;\n'
    '\tfor (int i = 0; i < 4; i++) {\n'
    '\t\tif (!s_textures[i]) continue;\n'
    '\t\tauto it = s_colourTargets.find(s_textures[i]->Data);\n'
    '\t\tif (it != s_colourTargets.end() && it->second == b.colour) draw.feedback = true;\n'
    '\t}\n'
    '\tdraw.indices = e.indexCount;\n'
    '\tfloat wide = (b.colour->wide && place != PLACE_STRETCH) ? s_wideScale : 1.0f;\n'
    '\tif (b.colour != BackTarget() && s_sceneTargets.count(s_renderTarget->Data) &&\n'
    '\t    (s_viewport.X != 0 || s_viewport.Y != 0 || s_viewport.Width < b.colour->width || s_viewport.Height < '
    'b.colour->height))\n'
    '\t\twide = 1.0f;\n'
    '\tfloat shift = 0;\n'
    '\tif (wide < 1.0f && place == PLACE_MIDDLE) shift = s_placeMove * 2.0f / b.colour->width * wide;\n'
    '\tdraw.map.screen[0] = 2.0f / b.colour->width;\n'
    '\tdraw.map.screen[1] = 2.0f / b.colour->height;\n'
    '\tdraw.map.screen[2] = wide;\n'
    '\tdraw.map.screen[3] = shift;\n'
    '\tdraw.map.half_pixel[0] = 1.0f / b.colour->hostWidth;\n'
    '\tdraw.map.half_pixel[1] = 1.0f / b.colour->hostHeight;\n'
    '\tif (!(s_constantMode & 0x10)) {\n'
    '\t\tfloat scale[4] = { s_viewport.Width * 0.5f, s_viewport.Height * -0.5f, s_viewport.MaxZ - s_viewport.MinZ, 0 };\n'
    '\t\tfloat offset[4] = { s_viewport.X + s_viewport.Width * 0.5f, s_viewport.Y + s_viewport.Height * 0.5f, '
    's_viewport.MinZ, 0 };\n'
    '\t\tmemcpy(draw.map.row58, scale, 16);\n'
    '\t\tmemcpy(draw.map.row59, offset, 16);\n'
    '\t} else {\n'
    '\t\tmemcpy(draw.map.row58, s_constants[58], 16);\n'
    '\t\tmemcpy(draw.map.row59, s_constants[59], 16);\n'
    '\t}\n'
    '\tconst CullAction action = view_cull.kept_draw(draw);\n'
    '\tif (began) view_cull.add_time(now_us() - began);\n'
    '\tif (action == CullAction::kLeaveOut && b.depth && b.colour->texture == BackTarget()->texture) {\n'
    '\t\tif (s_hdr && !s_hdrSceneDrawn && (!s_menu || s_stage)) s_hdrSceneDrawn = true;\n'
    '\t\tif (!s_scaleScene && !s_menu) s_scaleScene = true;\n'
    '\t}\n'
    '\treturn action;\n'
    '}\n\n')

VIEW_CULL = [
    # last in the entry: every kept draw compares the fields before it, which then share their cache lines
    after('device.cpp', '\tunsigned retry = 0;     // the frame it is looked at again, after changing too often\n',
          "\tjet2::device::GeometryBounds bounds;   // [jet2/port] its vertices' box (view_cull.h)\n",
          "a kept geometry's box"),
    after('device.cpp', 'e.attributes = attributes;',
          '\n\tif (jet2::device::view_cull.mode != jet2::device::CullMode::kOff)\n'
          '\t\tjet2::device::bound_geometry(e.bounds, s_fetched.data(), vertexCount, attributes);',
          'made once, from the vertices just kept, for the cull alone: 44 ms at one change of scene'),
    before('device.cpp', 'static bool DrawKept(DWORD type, UINT count, const WORD * indices, UINT first) {\n', CULL_KEPT,
           'the test of a kept draw'),
    ('device.cpp',
     'DrawPlaced(place, e.attributes, (gpu::Topology)e.topology, e.geometry, e.vertexCount, e.indexCount);',
     'const jet2::device::CullAction cull = jet2::device::view_cull.mode == jet2::device::CullMode::kOff\n'
     '\t\t? jet2::device::CullAction::kDraw : CullKept(place, e);   // out of line: off, it is one compare a draw\n'
     '\tif (cull == jet2::device::CullAction::kLeaveOut) return true;\n'
     '\tjet2::device::view_cull.marking = cull == jet2::device::CullAction::kDrawMarked;\n'
     '\tDrawPlaced(place, e.attributes, (gpu::Topology)e.topology, e.geometry, e.vertexCount, e.indexCount);\n'
     '\tjet2::device::view_cull.marking = false;', 1, 'a kept draw wholly outside is left out, or marked'),
    after('device.cpp', 'd.geometry = geometry;',
          '\n#ifdef JET2_GPU_PROVEN_OUTSIDE   // the GXM renderer\'s mark (gxm/device_patches.py)\n'
          '\t\td.provenOutside = jet2::device::view_cull.marking;\n'
          '#endif', 'JET2_CULL=check marks a draw proven outside'),
]

ADDRESS_HEADER = (Path(__file__).resolve().parent / 'address_check.h').as_posix()

CHECK_ADDRESS_REGISTER = (
    '// The address register check (jet2/port/device/address_check.h): every vertex fetched for a draw whose program\n'
    '// reads a constant through a0 is run on the CPU, with the constants as the GPU gets them (c58 and c59 as Prepare\n'
    '// writes them).\n'
    '// Never inlined: inlined into Submit, its loop and locals made Submit too big to stay inlined in the draw calls,\n'
    '// which every draw paid for with the check off.\n'
    '__attribute__((noinline))\n'
    'static void CheckAddressRegister(uint16_t attributes, UINT vertexCount) {\n'
    '\tVertexShaderObject * object = CurrentProgramObject();\n'
    '\tif (!object || object->program.empty()) return;\n'
    '\tconst UINT instructions = (UINT)object->program.size() / 4;\n'
    '\tif (!jet2::device::reads_through_address((const uint32_t *)object->program.data(), instructions)) return;\n'
    '\tstatic float c[192][4];\n'
    '\tmemcpy(c, s_constants, sizeof c);\n'
    '\tif (!(s_constantMode & 0x10)) {\n'
    '\t\tfloat scale[4] = { s_viewport.Width * 0.5f, s_viewport.Height * -0.5f, s_viewport.MaxZ - s_viewport.MinZ, 0 };\n'
    '\t\tfloat offset[4] = { s_viewport.X + s_viewport.Width * 0.5f, s_viewport.Y + s_viewport.Height * 0.5f, '
    's_viewport.MinZ, 0 };\n'
    '\t\tmemcpy(c[58], scale, 16);\n'
    '\t\tmemcpy(c[59], offset, 16);\n'
    '\t}\n'
    '\tUINT floats = 0;\n'
    '\tint at[16];\n'
    '\tfor (int i = 0; i < 16; i++) {\n'
    '\t\tat[i] = attributes & (1 << i) ? (int)floats : -1;\n'
    '\t\tif (at[i] >= 0) floats += 4;\n'
    '\t}\n'
    '\tjet2::device::address_check.begin_draw();\n'
    '\tfor (UINT n = 0; n < vertexCount; n++) {\n'
    '\t\tconst float * vertex = s_fetched.data() + (size_t)n * floats;\n'
    '\t\tfloat v[16][4], pos[4];\n'
    '\t\tfor (int i = 0; i < 16; i++) memcpy(v[i], at[i] >= 0 ? vertex + at[i] : s_vertexData[i], 16);\n'
    '\t\tRunVertexProgram(object->program.data(), instructions, v, c, pos);\n'
    '\t}\n'
    '\tjet2::device::address_check.end_draw(vertexCount);\n'
    '}\n\n')

# The address register check (address_check.h). With it off a draw tests the flag and does nothing else new: the check
# stays out of line and Submit stays inlined in the draw calls.
ADDRESS_CHECK = [
    after('shaders.cpp', '#include "xd3d.h"\n', f'#include "{ADDRESS_HEADER}"   // jet2/port/device\n',
          'the address register check'),
    ('shaders.cpp', 'if (Field(in[3], 1, 1)) index += a0;',
     'if (Field(in[3], 1, 1)) {\n\t\t\t\tindex += a0;\n'
     '\t\t\t\tif (jet2::device::address_check.on) jet2::device::address_check.read(a0, index);\n\t\t\t}',
     1, 'each read through a0 is told to the check, when it is on'),
    before('device.cpp', '// Draws the vertices in s_fetched through the indices in s_expanded.\n',
           CHECK_ADDRESS_REGISTER, 'the check of one draw'),
    ('device.cpp', 'static void Submit(gpu::Topology topology, uint16_t attributes, UINT vertexCount) {\n',
     '__attribute__((always_inline))\n'
     'static void Submit(gpu::Topology topology, uint16_t attributes, UINT vertexCount) {\n', 1,
     'inlined in the draw calls as before the check: with it, clang no longer does so by itself'),
    ('device.cpp', 'if (s_expanded.empty() || !vertexCount) return;\n\tPlace place = Dumping()',
     'if (s_expanded.empty() || !vertexCount) return;\n'
     '\tif (jet2::device::address_check.on) CheckAddressRegister(attributes, vertexCount);\n'
     '\tPlace place = Dumping()', 1, 'every draw that brings its vertices'),
    ('device.cpp', 's_watching = nullptr;\n\tif (Dumping()) return false;',
     's_watching = nullptr;\n\tif (Dumping() || jet2::device::address_check.on) return false;', 1,
     'while checking no geometry is kept or drawn, so every draw brings its vertices'),
]

# Edits of text the GXM renderer's list brings in, so this list must be applied after it (config.PATCH_LISTS' order).
AFTER_GXM = [
    ('device.cpp', 'memcmp(&now, &inputs, sizeof now)', 'jet2::device::words_differ(&now, &inputs, sizeof now)', 1,
     "the pixel constants' inputs, compared every draw"),
    ('device.cpp', 'memcmp(&key, &last, sizeof key)', 'jet2::device::words_differ(&key, &last, sizeof key)', 1,
     "the key of the GXM renderer's vertex constants, compared every draw"),
    # the setters' compare, run for every matrix, constant, light and material the game sets
    ('device.cpp', 'if (memcmp(to, from, bytes)) {', 'if (jet2::device::words_differ(to, from, bytes)) {', 1,
     'compared sixteen bytes at a time'),
    # A draw copies the registers written since the last copy, not all of them (constants_memo.h). s_constants is
    # written in two places, both through GxmSet; the helper tells the rows of a write that changed something.
    after('device.cpp', '\t\tmemcpy(to, from, bytes);\n\t\ts_gxmState++;\n\t}\n}\n',
          '// [device] GxmSet for the vertex program registers: a write that changes them tells Prepare which rows\n'
          '// (jet2/port/device/constants_memo.h).\n'
          'static void GxmSetRegisters(size_t first, const void * from, size_t bytes) {\n'
          '\tconst uint32_t before = s_gxmState;\n'
          '\tGxmSet(s_constants[first], from, bytes);\n'
          '\tif (s_gxmState != before)\n'
          '\t\tjet2::device::copied_registers.written((uint32_t)first, (uint32_t)((bytes + 15) / 16));\n'
          '}\n',
          'the setter of the registers'),
    ('device.cpp', 'GxmSet(s_constants[first], data, count * 16);', 'GxmSetRegisters(first, data, count * 16);', 1,
     "the game's constants"),
    ('device.cpp', 'GxmSet(s_constants[address], values.data(), values.size() * 4);',
     'GxmSetRegisters(address, values.data(), values.size() * 4);', 1, "a program's own constants"),
    # Only Prepare writes s_programConstants.c, and it writes rows 58 and 59 again below after every draw's copy.
    ('device.cpp', 'memcpy(s_programConstants.c, s_constants, count * 16);',
     'const jet2::device::CopiedRegisters::Rows rows = jet2::device::copied_registers.stale(count, s_constantMode);\n\t\t'
     'if (rows.count) memcpy(s_programConstants.c[rows.first], s_constants[rows.first], rows.count * 16);', 1,
     'the rows written since the last copy'),
    ('device.cpp', 'XMatrix worldView = Multiply(s_transforms[TS_WORLD], s_transforms[TS_VIEW]);',
     'static uint32_t jet2_matrices;\n\t\t\tif (jet2_matrices != s_gxmState) {\n\t\t\tjet2_matrices = s_gxmState;\n\t\t\t'
     'XMatrix worldView = Multiply(s_transforms[TS_WORLD], s_transforms[TS_VIEW]);', 1,
     "the fixed pipeline's matrices are made again only after a change"),
    after('device.cpp', 'for (int s = 0; s < 4; s++) vc.texture[s] = s_transforms[TS_TEXTURE0 + s];', '\n\t\t\t}',
          'the end of it'),
]

# What a draw paid for and did not need (CPU capture g1, docs/superpowers/notes/2026-12-23-m29-cpu-capture-g1.md,
# findings C2 to C7): work made again from inputs that did not change, and debug paths nothing has switched on.
PER_DRAW = [
    # C3: JSRF_SKIP, JSRF_ONLY and the dump's draw index are stepped over when none of them is on. A plain int, not
    # a guarded static: it is read at every draw. It is read at the first draw, as the two switches were, so a
    # switch given with --env is still seen.
    before('device.cpp', "\t\t// DEBUG: JSRF_SKIP=a-b leaves out the frame's draws a to b-1 (of those drawn here)\n",
           '\t\tstatic int jet2_switches = -1;   // [jet2/port] 1 when JSRF_SKIP or JSRF_ONLY is set\n'
           '\t\tif (jet2_switches < 0) jet2_switches = getenv("JSRF_SKIP") || getenv("JSRF_ONLY");\n'
           '\t\tif (!jet2_switches && !Dumping()) g_gpu->Submit(d);\n'
           '\t\telse {\n', 'no switch is on in play'),
    ('device.cpp', '(only < 0 || drawIndex == only || drawIndex < 3))\n\t\tg_gpu->Submit(d);\n',
     '(only < 0 || drawIndex == only || drawIndex < 3))\n\t\tg_gpu->Submit(d);\n\t\t}\n', 1, 'the end of it'),
    # C4: the reversed depth's first three numbers come from the projection alone; both of its writers count
    after('device.cpp', 'static XMatrix s_transforms[TS_MAX];\n',
          'static uint32_t s_projectionWrites = 1;   // [jet2/port] the writes of s_transforms[TS_PROJECTION] '
          '(ReverseDepth)\n', "the count of the projection's writes"),
    after('device.cpp', 'memset(&s_transforms[i], 0, sizeof(XMatrix));\n', '\t\ts_projectionWrites++;\n',
          'the initialiser writes every transform'),
    before('device.cpp',
           '\t// the game culls against the 4:3 view it asked for: widen its two side planes to what the window shows\n',
           '\tif (state == TS_PROJECTION) s_projectionWrites++;   // [jet2/port] ReverseDepth makes its numbers again\n',
           'the setter'),
    before('device.cpp', '\tconst XMatrix & p = s_transforms[TS_PROJECTION];\n\tbool perspective = ',
           '\t// [jet2/port] asked for every draw: made again only after a write of the projection (the count above)\n'
           '\tstatic uint32_t jet2_madeFor;\n\tstatic float jet2_made[3];\n'
           '\tif (jet2_madeFor != s_projectionWrites) {\n\tjet2_madeFor = s_projectionWrites;\n',
           'the memo of the three numbers'),
    after('device.cpp', '\tout[2] = perspective;\n',
          '\tmemcpy(jet2_made, out, sizeof jet2_made);\n\t}\n\tmemcpy(out, jet2_made, sizeof jet2_made);\n',
          'kept, and given to every draw'),
    # C6: the scissor's two (a narrowed draw's three) ceilings, a libm call each (draw_math.h)
    ('device.cpp', '(LONG)ceilf(', '(LONG)jet2::device::ceil_to_int(', 3, 'no rounding instruction on the Cortex-A9'),
    # C5: a key's words 48 to 127 are never written; they are zero once, in Prepare's static buffer, and only the
    # words in use are cleared for a draw
    ('shaders.cpp', '\tmemset(key, 0, PIXEL_KEY_SIZE * sizeof *key);\n',
     '\tstatic_assert(PIXEL_KEY_HDR < 48, "[jet2/port] a key uses its first 48 words (device.cpp, PIXEL_KEY_USED)");\n'
     '\tmemset(key, 0, 48 * sizeof *key);   // [jet2/port] the words in use; the rest stay zero (device.cpp, Prepare)\n',
     1, 'the words in use'),
    ('device.cpp', '\tuint32_t pixelKey[PIXEL_KEY_SIZE];\n',
     '\tstatic_assert(PIXEL_KEY_USED == 48, "[jet2/port] the words MakePixelKey clears (shaders.cpp)");\n'
     '\tstatic uint32_t pixelKey[PIXEL_KEY_SIZE];   // [jet2/port] zero past the words MakePixelKey clears and writes\n',
     1, 'zero once'),
    # C2: asked for every effect element and stage object. The factor is a function of the distance alone, so it is
    # kept with the distance it was made from; -1 is no distance, so the first call reads the options as before.
    ('window.cpp', 'extern "C" float HostDrawDistance(void) {\n\tReadOptions();\n',
     'extern "C" float HostDrawDistance(void) {\n'
     '\tstatic int jet2_distance = -1;   // [jet2/port] the distance jet2_factor was made from\n'
     '\tstatic float jet2_factor;\n'
     '\tif (g_options.objectDistance == jet2_distance) return jet2_factor;\n'
     '\tReadOptions();\n', 1, 'the kept factor'),
    ('window.cpp', '\treturn g_options.objectDistance / 500.0f;\n',
     '\tjet2_distance = g_options.objectDistance;\n\treturn jet2_factor = g_options.objectDistance / 500.0f;\n', 1,
     'made again when the distance differs'),
    # A setting of the pause screen writes g_options, which the device thread draws with, and with a frame in flight it
    # may still be playing the frame before (spec M30-D21). So the change waits until it has played everything, as the
    # display settings do in device.cpp (calls/calls_patches.py, whose check takes device.cpp only).
    ('window.cpp', 'extern "C" void HostGraphicsChange(int item, int direction) {\n\tReadOptions();\n',
     'extern "C" void jet2_calls_wait_played(void);   // [jet2/port] calls/device_side.h\n'
     'extern "C" void HostGraphicsChange(int item, int direction) {\n'
     '\tjet2_calls_wait_played();   // [jet2/port] the options change with the device thread idle (spec M30-D21)\n'
     '\tReadOptions();\n', 1, 'a setting changes with the device thread idle'),
]

# The pacing of ticks and frames (late_ticks.h): how many ticks of logic a drawn frame may hold, and the count of them in
# the frame phases line. JET2_EVERY_TICK makes a run whose frames another run can be compared with (docs/superpowers/
# specs/2026-12-23-m30-device-thread-design.md, section 4): HostSkipDraw has counted the tick by then, so only the
# decision to skip changes. The network session's and the replay's early returns stay as they are.
PACING = [
    after('device.cpp', '\ts_ticks++;\n\ts_ticked = true;\n',
          '\tjet2_phase_tick();   // [jet2/port] the frame phases line counts the ticks of logic\n',
          'every tick is counted'),
    before('device.cpp', '\tif (!s_device || s_fast || net::Session()) return 0;\n',
           '\tif (jet2::device::every_tick()) return 0;   // [jet2/port] JET2_EVERY_TICK: a tick is a frame\n',
           'no tick goes undrawn'),
    ('device.cpp',
     '\tif (now > s_next + period && skipped + 1 < g_options.logic / 30 && !(per > 1 && phase == per - 1 && !drawn)) {\n',
     '\t// [jet2/port] up to JET2_MAX_TICKS ticks a drawn frame (Jet2: 2 at 60 Hz), so that the game keeps its speed\n'
     '\t// down to 60 / JET2_MAX_TICKS frames a second; the tick after one the mission hid is drawn (late_ticks.h)\n'
     '\tif (jet2::device::skip_tick(now, s_next, period, skipped, jet2::device::max_ticks()) && '
     '!jet2::device::late_tick.hid_last_tick() && !(per > 1 && phase == per - 1 && !drawn)) {\n', 1,
     'a drawn frame holds as many ticks as the option allows'),
]

# Prepare and the placement ask for every texture of a draw whether its memory is a render target (target_map.h).
TARGET_MAPS = [
    ('device.cpp', 'static std::unordered_map<size_t, Target *> s_colourTargets;',
     'static jet2::device::TargetMap<Target *> s_colourTargets;   // [jet2/port] a filter in front', 1,
     'a texture that is no target is not looked up'),
    ('device.cpp', 'static std::unordered_map<size_t, bool> s_sceneTargets;',
     'static jet2::device::TargetMap<bool> s_sceneTargets;   // [jet2/port] a filter in front', 1,
     'nor in the map of the scene\'s targets'),
]

HOST_EDITS = (TARGET_MAPS + TEXTURES + MEMO + GEOMETRY + COUNTERS + DRAW_PATH + PLACEMENT + VIEW_CULL + ADDRESS_CHECK + PER_DRAW +
              PACING + AFTER_GXM)


def host_edits():
    """HOST_EDITS, as a module of the build's patch lists gives them."""
    return list(HOST_EDITS)

DECLARE = 'extern "C" void jet2_memory_written(const void *);   // jet2/port/device/hooks.cpp\n'
DECLARE_RELEASING = 'extern "C" void jet2_memory_releasing(const void *, size_t);   // jet2/port/device/hooks.cpp\n'

GAME_EDITS = [
    # every free that can unmap memory calls this first (host/crt.cpp, stubs/watch.cpp): the worker lets go of it
    before('JSRF/Files/WideFiles.cpp', 'void WideBlockFreed(void * block, size_t size) {\n', DECLARE_RELEASING,
           'declare it'),
    after('JSRF/Files/WideFiles.cpp', 'void WideBlockFreed(void * block, size_t size) {\n',
          '\tjet2_memory_releasing(block, size);\n', 'a block is about to be freed'),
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
