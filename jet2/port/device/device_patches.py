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
          '\tstd::vector<jet2::device::UnsetPixels> converted;   // [jet2/port/gxm] levels converted in one pass\n',
          'the levels converted by our routine, kept until the texture is made'),
    ('textures.cpp', '\t\t\t} else {\n\t\t\t\tstd::vector<uint8_t> linear;\n',
     '\t\t\t} else if (!info.linear && depth == 1 && jet2gxm::xbox_swizzled_convertible(info.format, width, height)) {\n'
     '\t\t\t\t// [jet2/port/gxm] one pass, the same pixels, into memory that is not zeroed first: each is written\n'
     '\t\t\t\tconverted.push_back(jet2::device::unset_pixels((size_t)width * height));\n'
     '\t\t\t\tif (!converted.back()) return false;\n'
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
    # The two reads miss the cache for nearly every kept draw, so they are the worker's (verifier.h Look), but for a
    # buffer the game has rewritten before (changes), where a stale frame would show.
    ('device.cpp',
     'uint64_t sample = Sample(vertices, vertexBytes) ^ (indices ? Sample(indices, indexBytes) * 3 : 0);\n\tif (',
     'const bool sampleSame = (jet2::device::sample_later.on() && !e.changes &&\n\t\t\t'
     'jet2::device::tracker.look_later(e.samples, e.verify, { vertices, vertexBytes }, { indices, indexBytes }, '
     'buffer->Data, vertexWritten)) ||\n\t\te.samples.same_at_next_place(vertices, vertexBytes, indices, '
     'indexBytes);\n\tif (', 1,
     'a kept draw reads one place of each buffer, or leaves it to the worker'),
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
    # the GXM renderer's geometry pool is 32 MiB, not a PC's video memory (keep_policy.h)
    after('device.cpp', 'static UINT s_keepRoom = KEEP_A_FRAME;\n', 'static jet2::device::KeepPolicy s_keepPolicy;\n',
          'when meshes are kept and let go'),
    ('device.cpp',
     '\ts_keepRoom = KEEP_A_FRAME;\n'
     '\tif (s_drawFrame % 512) return;\n'
     '\tunsigned age = s_geometryBytes > (768u << 20) ? 512 : 8192;\n',
     '\ts_keepRoom = s_keepPolicy.may_keep(s_drawFrame) ? KEEP_A_FRAME : 0;\n'
     '\tconst unsigned age = s_keepPolicy.age_to_drop(s_drawFrame, s_geometryBytes);\n'
     '\tif (!age) return;\n', 1, 'a full pool is looked over at the next frame, not at the next 512th'),
    ('device.cpp', '\tif (!e.geometry) return;\n\ts_keepRoom -= std::min(s_keepRoom, bytes);\n',
     '\tif (!e.geometry) {\n'
     '\t\ts_keepPolicy.refused(s_drawFrame);\n'
     '\t\ts_keepRoom = 0;\n'
     '\t\treturn;\n'
     '\t}\n'
     '\ts_keepRoom -= std::min(s_keepRoom, bytes);\n', 1, 'a refused mesh ends the keeping for some frames'),
    after('device.cpp', 'static void ContiguousFree(void * memory) {\n',
          '\tjet2::device::written((uintptr_t)memory);\n', 'memory that may be given out again'),
    before('device.cpp', '*data = (BYTE *)buffer->Data + offset;', 'jet2::device::written(buffer->Data);\n\t',
           'the game is about to write the vertex buffer'),
]

FETCH_LOOPS = 8   # of FetchAttribute, one for each format

FETCH = [
    # The vertices and indices of a draw are written whole after each resize (FetchAttribute gives every element of its
    # four floats a value, and Expand every index), and read in step with their source, which is seldom in a cache.
    ('device.cpp', 'static std::vector<float> s_fetched;', 'static jet2::device::UnsetVector<float> s_fetched;', 1,
     'the vertices of a draw are not zeroed before they are written'),
    ('device.cpp', 'static std::vector<uint32_t> s_expanded;', 'static jet2::device::UnsetVector<uint32_t> s_expanded;',
     1, 'nor its indices'),
    ('device.cpp', 'static gpu::Topology Expand(DWORD type, UINT count, std::vector<uint32_t> & out, F index) {',
     'static gpu::Topology Expand(DWORD type, UINT count, jet2::device::UnsetVector<uint32_t> & out, F index) {', 1,
     'as s_expanded'),
    after('device.cpp', 'static void FetchAttribute(const BYTE * source, UINT sourceStride, BYTE type, float * out, '
          'UINT stride, UINT count) {\n', '\tconst UINT ahead = jet2::device::vertex_prefetch(sourceStride);\n',
          'how far ahead each vertex is asked for'),
    ('device.cpp', 'i++, source += sourceStride, out += stride)',
     'i++, source += sourceStride, out += stride, __builtin_prefetch(source + ahead))', FETCH_LOOPS,
     'every loop of FetchAttribute that reads the vertices asks for them ahead'),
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

# A kept draw of an entry that is as it was, from the table of two lines (kept_table.h) instead of the map's node.
# Everything the long way checks is checked here too; anything to look at (a write, a turn, a suspect, a sample word)
# goes the long way, which drops the copy before it changes the entry and puts it back once all is well.
DRAW_HOT = (
    '// [jet2/port] A kept draw from the copy of its entry (jet2/port/device/kept_table.h). -1: go the long way; 0: not\n'
    '// drawn, as DrawKept\'s false; 1: drawn.\n'
    'static int DrawHot(const GeometryKey & key, UINT count, const WORD * indices, UINT first, UINT stride) {\n'
    '\tconst unsigned slot = s_kept.find(key);\n'
    '\tif (slot == s_kept.kNone) return -1;\n'
    '\tjet2::device::KeptHot & hot = s_kept.hot(slot);\n'
    '\tGeometryEntry * e = s_kept.full(slot);\n'
    '\tstatic jet2::device::GenerationMemo indexGeneration, vertexGeneration;\n'
    '\tconst uintptr_t vertexBase = key.vertices;\n'
    '\t// with s_keptSince the copy holds Generations::since\'s word for the bases, one line each in place of two\n'
    '\tconst uint32_t indexWritten = !indices ? 1 : s_keptSince\n'
    '\t\t? jet2::device::tracker.generations.since((uintptr_t)D3D__IndexData)\n'
    '\t\t: indexGeneration.of(jet2::device::tracker.generations, jet2::device::tracker.announced, '
    '(uintptr_t)D3D__IndexData);\n'
    '\tconst uint32_t vertexWritten = s_keptSince ? jet2::device::tracker.generations.since(vertexBase)\n'
    '\t\t: vertexGeneration.of(jet2::device::tracker.generations, jet2::device::tracker.announced, vertexBase);\n'
    '\tif (indexWritten != hot.index_written || vertexWritten != hot.vertex_written ||\n'
    '\t    (int32_t)(jet2::device::tracker.schedule.frame() - hot.turn) >= 0 ||\n'
    '\t    jet2::device::tracker.suspected(e->verify)) return -1;\n'
    '\tconst BYTE * vertices = (const BYTE *)vertexBase + (size_t)(first + hot.low) * stride;\n'
    '\tconst size_t vertexBytes = (size_t)hot.vertex_count * stride, indexBytes = (size_t)count * 2;\n'
    '\tconst jet2::device::GeometrySample::Words & words = s_kept.words(slot);\n'
    '\tconst bool looks = !jet2::device::half_looks.on() || '
    's_kept.looks_in(slot, jet2::device::tracker.schedule.frame());\n'
    '\tif (looks && !(jet2::device::sample_later.on() && jet2::device::tracker.look_later(words, hot.next_place, e->verify, '
    '{ vertices, vertexBytes }, { indices, indexBytes }, vertexBase, vertexWritten, s_keptSince)) &&\n'
    '\t    !jet2::device::GeometrySample::same_next(words, hot.next_place, vertices, vertexBytes, indices, indexBytes)) {\n'
    '\t\t// the long way looks at the same place, and hashes\n'
    '\t\te->samples = jet2::device::GeometrySample(words, (uint8_t)(hot.next_place - 1));\n'
    '\t\treturn -1;\n'
    '\t}\n'
    '\thot.frame = s_drawFrame;\n'
    '\tPlace place = PlaceQuick(hot.vertex_count);\n'
    '\tif (place == PLACE_UNKNOWN) place = PlaceFromFirstVertex(hot.vertex_count, first + hot.low);\n'
    '\tif (place == PLACE_UNKNOWN) return 0;\n'
    '\tjet2::device::kept_draw();\n'
    '\tDrawPlaced(place, hot.attributes, (gpu::Topology)hot.topology, (gpu::Geometry *)hot.geometry, '
    'hot.vertex_count, hot.index_count);\n'
    '\treturn 1;\n'
    '}\n\n'
    '// The copy of an entry that is kept and was never rewritten; one of over 64K vertices or indices is not copied.\n'
    'static void KeepHot(const GeometryKey & key, GeometryEntry & e, bool indexed) {\n'
    '\tif (e.changes || e.vertexCount > 0xFFFF || e.indexCount > 0xFFFF || e.low > 0xFFFF) return;\n'
    '\tuint32_t indexWritten = e.indexWritten, vertexWritten = e.vertexWritten;\n'
    '\tif (s_keptSince) {\n'
    '\t\t// asked before the generations are compared, so that a write in between shows in one or the other\n'
    '\t\tconst uint32_t indexSince = indexed ? jet2::device::tracker.generations.since((uintptr_t)D3D__IndexData) : 1;\n'
    '\t\tconst uint32_t vertexSince = jet2::device::tracker.generations.since(key.vertices);\n'
    '\t\tif ((indexed && jet2::device::generation((uintptr_t)D3D__IndexData) != e.indexWritten) ||\n'
    '\t\t    jet2::device::generation(key.vertices) != e.vertexWritten) return;   // written since: no copy\n'
    '\t\tindexWritten = indexSince;\n'
    '\t\tvertexWritten = vertexSince;\n'
    '\t}\n'
    '\tjet2::device::KeptHot hot = { e.geometry, indexWritten, vertexWritten,\n'
    '\t\tjet2::device::tracker.schedule.next_turn(e.verify), s_drawFrame, (uint16_t)e.vertexCount, '
    '(uint16_t)e.indexCount,\n'
    '\t\t(uint16_t)e.low, e.attributes, e.topology, 0 };   // fill takes the place from the sample\n'
    '\ts_kept.fill(key, hot, &e, e.samples);\n'
    '}\n\n')

# The hot copies beside the map: s_keptOn follows the switch, and a copy never outlives a change of its entry.
KEPT_HOT = [
    after('device.cpp', 'static jet2::device::Recent<decltype(s_geometry), 2048> s_recentGeometry;\n',
          'static jet2::device::KeptTable<GeometryKey, GeometryEntry> s_kept;\nstatic bool s_keptOn, s_keptSince;\n',
          'the copies of the entries a draw reads'),
    before('device.cpp', 's_recentGeometry.forget();   // the sweep erases entries', 's_kept.clear();\n\t',
           'the sweep sees the frames the copies were drawn in, and erases what none points to'),
    before('device.cpp', 'GeometryEntry & e = s_recentGeometry.of(s_geometry, key, GeometryKeyHash()(key));',
           'if (jet2::device::kept_hot.on() != s_keptOn) {\n\t\ts_kept.clear();\n\t\ts_keptOn = !s_keptOn;\n\t}\n'
           '\tif (jet2::device::kept_since.on() != s_keptSince) {   // what the copies hold changes: none is left\n'
           '\t\ts_kept.clear();\n\t\ts_keptSince = !s_keptSince;\n\t}\n'
           '\tif (s_keptOn) {\n\t\tconst int hot = DrawHot(key, count, indices, first, stride);\n'
           '\t\tif (hot >= 0) return hot != 0;\n\t\ts_kept.forget(key);   // the long way may change the entry\n\t}\n\t',
           'a kept draw of an unchanged entry'),
    before('device.cpp', 'Place place = PlaceQuick(e.vertexCount);\n\tif (place == PLACE_UNKNOWN) place = PlaceFromFirstVertex(',
           'if (s_keptOn) KeepHot(key, e, indices != nullptr);\n\t', 'copied once all is well'),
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
    '\tconst bool fullView = (s_viewport.X == 0 && s_viewport.Y == 0 && s_viewport.Width >= target.width && '
    's_viewport.Height >= target.height) || jet2_boost_view(target.width, target.height);\n'
    '\treturn jet2::device::may_stretch(textured, scene, fullView, transformed, D3D__RenderState[RS_LIGHTING] != 0, '
    's_menu);\n'
    '}\n\n')

PLACE_FROM_FIRST_VERTEX = (
    '// PlaceQuick answers UNKNOWN for a title draw of at most 24 vertices only because the title may move it outward.\n'
    '// When its state cannot stretch it, PlaceOf leaves at its first vertex on the picture with PLACE_MIDDLE, whatever\n'
    '// the other vertices are. So one vertex is fetched: on the picture, the kept geometry is drawn in the middle (with\n'
    '// s_placeMove 0, as after the long way); off it, the draw goes the long way.\n'
    'static Place PlaceFromFirstVertex(UINT vertexCount, UINT firstVertex) {\n'
    '\tif (vertexCount > 24 || !TitleDraw()) return PLACE_UNKNOWN;\n'
    '\tconst bool transformed = !CurrentProgramObject() && (s_vertexHandle & 0xE) == 4;\n'
    '\tif (StateMayStretch(XDecodeTexture(s_renderTarget), transformed)) return PLACE_UNKNOWN;\n'
    '\treturn PlaceOf(Fetch(firstVertex, 1, nullptr, 0), vertexCount, true);\n'
    '}\n\n')

# PlaceOf's vertex program reads the game's constant table with c58 and c59 set for the viewport. They are written in
# place and put back (temporary_rows.h) instead of in a copy of all 192 registers made for every such draw. Only the
# device layer's thread touches s_constants, and RunVertexProgram only reads it. These come after DRAW_PATH, one of
# whose edits is anchored on the line the first of these replaces.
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
           PLACE_FROM_FIRST_VERTEX + DRAW_HOT, "a title draw's place from one vertex, and a draw from the table"),
    ('device.cpp', 'Place place = PlaceQuick(e.vertexCount);\n\tif (place == PLACE_UNKNOWN) return false;',
     'Place place = PlaceQuick(e.vertexCount);\n'
     '\tif (place == PLACE_UNKNOWN) place = PlaceFromFirstVertex(e.vertexCount, first + e.low);\n'
     '\tif (place == PLACE_UNKNOWN) return false;', 1, "a title draw's kept geometry is drawn"),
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
     'inlined in the draw calls: with the check, clang no longer does so by itself'),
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
    # kept with the distance it was made from; -1 is no distance, so the first call reads the options.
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

# The boost at full frame rate (HostShrinkScene): the small picture its ripple reads in the next frame. Jet2 draws it in
# the middle of the frame, which ends the picture's GPU scene and starts another that loads its colour and depth again,
# and blurs it in the ripple, with seventeen reads for each pixel of the screen. Here it is drawn after the game's last
# draw, blurred already (shrink_shader.h), and the ripple reads it once.
SHRINK_SHADER = (Path(__file__).resolve().parent / 'shrink_shader.h').as_posix()
# The boost's two screen-wide quads in one opaque draw (boost_picture.h): the game asks for it in place of the two
# (game_patches.py), and the device thread draws it where the second was due, with that draw's state.
BOOST_SHADER = (Path(__file__).resolve().parent / 'boost_shader.h').as_posix()
BOOST_PICTURE = (Path(__file__).resolve().parent / 'boost_picture.h').as_posix()
BOOST_DRAW = (
    '// [jet2/port] The boost\'s ripple and the scene\'s picture blended over it, in one opaque draw (boost_picture.h). The\n'
    '// game asked with the second quad\'s state set, but for the bump map\'s address modes, which are the first\'s\n'
    '// (`address`). The state\'s depth test and write stay.\n'
    'extern "C" void HostBoostPicture(void * bump, void * ghost, void * scene, float fade, DWORD alpha, const float * matrix, '
    'float depth, DWORD address) {\n'
    '\tif (!s_device || !bump || !ghost || !scene) return;\n'
    '\tXPixelContainer * smallTexture = (XPixelContainer *)ghost, * pictureTexture = (XPixelContainer *)scene;\n'
    '\tTarget * small = ColourTarget(smallTexture), * picture = ColourTarget(pictureTexture);\n'
    '\tHostTexture map;\n'
    '\tif (!HostGetTexture((XPixelContainer *)bump, map)) return;\n'
    '\tstatic gpu::Shader * vs, * ps;\n'
    '\tif (!vs) {\n'
    '\t\tvs = g_gpu->CreateShader(gpu::STAGE_VERTEX, jet2::device::kBoostPictureVertex, 0);\n'
    '\t\tps = g_gpu->CreateShader(gpu::STAGE_PIXEL, jet2::device::kBoostPicturePixel, 0);\n'
    '\t}\n'
    '\tif (!vs || !ps) return;\n'
    '\tBound b = CurrentTargets();\n'
    '\tstatic jet2::device::BoostConstants k;\n'
    '\tk = jet2::device::boost_constants(fade, alpha, matrix, depth, (int32_t)D3D__RenderState[RS_ZBIAS],\n'
    '\t                                  b.colour->hostWidth, b.colour->hostHeight, small->width, small->height,\n'
    '\t                                  picture->width, picture->height);\n'
    '\tk.vertex.bump[0] *= map.scaleU, k.vertex.bump[2] *= map.scaleU;\n'
    '\tk.vertex.bump[1] *= map.scaleV, k.vertex.bump[3] *= map.scaleV;\n'
    '\tgpu::Draw d;\n'
    '\tmemset(&d, 0, sizeof d);\n'
    '\tFixedState(b.depth != nullptr, false, d);\n'
    '\td.state.blendEnable = 0;\n'
    '\td.state.cull = gpu::CULL_NONE;\n'
    '\td.state.wireframe = 0;\n'
    '\td.state.topology = gpu::TOPOLOGY_TRIANGLES;\n'
    '\td.colour = b.colour->texture;\n'
    '\td.depth = b.depth;\n'
    '\td.textures[0] = map.texture;\n'
    '\td.textures[1] = small->texture;\n'
    '\td.textures[2] = picture->texture;\n'
    '\td.samplers[0] = SamplerOf(0, false, map.hd);\n'
    '\tfor (int i = 0; i < 3; i++) {   // stage 0\'s address modes when the first quad was due, as SamplerOf\'s\n'
    '\t\tDWORD mode = address >> (8 * i) & 0xFF;\n'
    '\t\td.samplers[0].address[i] = mode == 2 ? gpu::ADDRESS_MIRROR : mode == 3 || mode == 5 ? gpu::ADDRESS_CLAMP\n'
    '\t\t                           : mode == 4 ? gpu::ADDRESS_BORDER : gpu::ADDRESS_WRAP;\n'
    '\t}\n'
    '\td.samplers[1] = SamplerOf(1, s_sceneTargets.count(smallTexture->Data) != 0, false);\n'
    '\td.samplers[2] = SamplerOf(0, s_sceneTargets.count(pictureTexture->Data) != 0, false);\n'
    '\td.viewport[2] = (float)b.colour->hostWidth;\n'
    '\td.viewport[3] = (float)b.colour->hostHeight;\n'
    '\td.scissor = { 0, 0, (LONG)b.colour->hostWidth, (LONG)b.colour->hostHeight };   // the game asks in the whole view\n'
    '\td.vertexShader = vs;\n'
    '\td.pixelShader = ps;\n'
    '\td.vertexConstants = &k.vertex;\n'
    '\td.vertexConstantBytes = sizeof k.vertex;\n'
    '\td.pixelConstants = &k.pixel;\n'
    '\td.pixelConstantBytes = sizeof k.pixel;\n'
    '\tstatic const uint32_t indices[3] = { 0, 1, 2 };\n'
    '\td.indices = indices;\n'
    '\td.indexCount = 3;\n'
    '\tif (!s_scaleScene && !s_menu && d.depth && d.colour == BackTarget()->texture) s_scaleScene = true;\n'
    '\tg_gpu->Submit(d);\n'
    '}\n\n')
BOOST = [
    before('device.cpp', '// Draws a draw at its place: from geometry kept on the GPU', BOOST_DRAW,
           'the two quads of the boost are one draw'),
    after('device.cpp', '\tbool wide = false;\n',
          '\tbool jet2_blurred = false;                 // [jet2/port] made by jet2_shrink_now, with its blur\n',
          'the ripple does not blur it again'),
    before('device.cpp', 'static void ForgetTargets(size_t data) {\n',
           f'#include "{SHRINK_SHADER}"   // jet2/port/device\n'
           f'#include "{BOOST_SHADER}"\n'
           f'#include "{BOOST_PICTURE}"\n'
           '// [jet2/port] The shrink HostShrinkScene asked for in this frame, drawn at its end (Present). A later one of the\n'
           '// same frame takes its place, as it would overwrite the picture.\n'
           'static struct { Target * from, * to; } jet2_shrink;\n'
           'static void jet2_shrink_now();\n\n'
           '// [jet2/port] The viewport is the view of a boost\'s scene (jet2/port/device/placement.h).\n'
           'static bool jet2_boost_view(UINT width, UINT height) {\n'
           '\treturn jet2::device::boost_view(s_viewport.X, s_viewport.Y, s_viewport.Width, s_viewport.Height, width, '
           'height);\n'
           '}\n\n', 'what is asked for'),
    # A boost's scene is drawn in the part of its target that the screen shows (game_patches.py), which counts as whole.
    after('device.cpp', '\t// inside its corner and left a black wedge down the panel\'s left side\n'
          '\tif (b.colour != BackTarget() && s_sceneTargets.count(s_renderTarget->Data) &&\n',
          '\t    !jet2_boost_view(b.colour->width, b.colour->height) &&   // [jet2/port]\n', 'as wide as the screen'),
    ('device.cpp', '\tif (!fullView) return PLACE_MIDDLE;\n',
     '\tif (!fullView && !jet2_boost_view(target.width, target.height)) return PLACE_MIDDLE;   // [jet2/port]\n', 1,
     'a fade in it reaches the sides'),
    before('device.cpp', '\t// a lit mesh over the whole screen in a menu (character select\'s grey backdrop) keeps its',
           '\tfullView = fullView || jet2_boost_view(target.width, target.height);   // [jet2/port]\n', 'and here'),
    after('device.cpp', '\t\tTarget * t = it->second;\n\t\tShownForget(t);\n',
          '\t\tif (jet2_shrink.from == t || jet2_shrink.to == t) jet2_shrink = {};   // [jet2/port]\n',
          'a target let go before the frame\'s end'),
    after('device.cpp', '\tif (!src || !dst || src == dst) return;\n',
          '\tjet2_shrink = { src, dst };   // [jet2/port] drawn at the frame\'s end\n'
          '\tdst->jet2_blurred = true;\n'
          '}\n\n'
          'static void jet2_shrink_now() {\n'
          '\tTarget * src = jet2_shrink.from, * dst = jet2_shrink.to;\n'
          '\tif (!src) return;\n'
          '\tjet2_shrink = {};\n', 'the rest is the drawing'),
    ('device.cpp', '\t\tvs = g_gpu->CreateShader(gpu::STAGE_VERTEX, vertex, 0);\n'
     '\t\tps = g_gpu->CreateShader(gpu::STAGE_PIXEL, pixel, 0);\n\t}\n\tif (!vs || !ps) return;\n'
     '\t// the smaller picture\'s pixel,',
     '\t\t(void)vertex, (void)pixel;   // [jet2/port] the shrink alone: the port\'s blurs too\n'
     '\t\tvs = g_gpu->CreateShader(gpu::STAGE_VERTEX, jet2::device::kShrinkBlurVertex, 0);\n'
     '\t\tps = g_gpu->CreateShader(gpu::STAGE_PIXEL, jet2::device::kShrinkBlurPixel, 0);\n\t}\n'
     '\tif (!vs || !ps) return;\n\t// the smaller picture\'s pixel,', 1, 'the shaders that blur'),
    ('device.cpp', '\td.vertexConstants = d.pixelConstants = texel;\n'
     '\td.vertexConstantBytes = d.pixelConstantBytes = sizeof texel;\n'
     '\td.indices = indices;\n\td.indexCount = 3;\n',
     '\t// [jet2/port] the seventeen places, and three bands of rows for the two mirrors (shrink_shader.h)\n'
     '\t(void)texel, (void)indices;\n'
     '\tstatic jet2::device::ShrinkConstants k;\n'
     '\tk = jet2::device::shrink_constants((float)dst->hostWidth, (float)dst->hostHeight);\n'
     '\td.vertexConstants = &k;\n'
     '\td.vertexConstantBytes = sizeof k;\n'
     '\td.indices = jet2::device::kShrinkIndices;\n'
     '\td.indexCount = 18;\n', 1, 'the blur\'s coordinates come from the vertex program'),
    ('device.cpp', 'if (info.width * 2 <= s_guestWidth) {', 'if (info.width * 2 <= s_guestWidth && !target->jet2_blurred) {',
     1, 'no second blur'),
    after('device.cpp', '\tNextScene();\n\tTarget * back = BackTarget();\n',
          '\tjet2_shrink_now();   // [jet2/port]\n', 'the frame\'s last draw is made'),
]

# Prepare makes again only the parts of a draw whose state changed (prepare_parts.h holds the parts, the state
# words each reads and the rule). The record of the draws (DrawPlaced's static one) and the two constant buffers
# keep what a part not made again made before.
PARTS_PIXEL_SHADER = (
    '\t// [jet2/port] The shader of every key seen, found by a hash of its words where the last key is not it: a frame\n'
    '\t// alternates between few keys, and a known one then costs no division, no walk of the map and no copy of its 192\n'
    '\t// bytes. A node of the map stays where it is and none is erased, so the pointers stand. The lines below are not\n'
    '\t// reached.\n'
    '\tstatic const std::pair<const PixelKey, gpu::Shader *> * known[64], * latest;\n'
    '\tif (latest && !jet2::device::words_differ(key, latest->first.words, sizeof latest->first.words)) return latest->second;\n'
    '\tconst std::pair<const PixelKey, gpu::Shader *> * & slot = known[jet2::device::hash_bytes(key, sizeof(PixelKey)) & 63];\n'
    '\tif (!slot || jet2::device::words_differ(key, slot->first.words, sizeof slot->first.words)) {\n'
    '\t\tPixelKey k;\n'
    '\t\tmemcpy(k.words, key, sizeof k.words);\n'
    '\t\tauto it = found.find(k);\n'
    '\t\tif (it == found.end()) {\n'
    '\t\t\tgpu::Shader * shader = PixelShaderFor(key);\n'
    '\t\t\tif (!shader) return nullptr;\n'
    '\t\t\tit = found.emplace(k, shader).first;\n'
    '\t\t}\n'
    '\t\tslot = &*it;\n'
    '\t}\n'
    '\tlatest = slot;\n'
    '\treturn slot->second;\n'
)

PARTS_FIXED_SHADER = (
    '\t// [jet2/port] The keys asked before the last are kept by their hash, so that fixed-function draws alternating\n'
    '\t// between a few cost no walk of the map and no division (the map stays, for every other key)\n'
    '\tstatic std::pair<FixedKey, gpu::Shader *> known[16];\n'
    '\t// (JET2_M33_SCALAR: the place is one multiply of each word, not FixedKeyHash\'s three of 64 bits)\n'
    '\tconst bool jet2_few = jet2::device::scalar_compare.on();\n'
    '\tconst auto jet2_at = [jet2_few](const FixedKey & key) -> unsigned {\n'
    '\t\tif (!jet2_few) return FixedKeyHash()(key) & 15;\n'
    '\t\treturn (key.fixed[0] * 2654435761u ^ key.fixed[1] * 2246822519u ^ key.fixed[2] * 3266489917u ^\n'
    '\t\t        key.fixed[3] * 668265263u ^ key.attributes * 374761393u) >> 28;\n'
    '\t};\n'
    '\tif (lastShader) known[jet2_at(last)] = { last, lastShader };\n'
    '\tconst std::pair<FixedKey, gpu::Shader *> & slot = known[jet2_at(k)];\n'
    '\tif (slot.second && slot.first == k) {\n'
    '\t\tlast = k;\n'
    '\t\treturn lastShader = slot.second;\n'
    '\t}\n'
)

# The numbers prepare_parts.h reads the state words by, against Jet2's own.
PARTS_ASSERTS = (
    '// [jet2/port] prepare_parts.h names the state words by number: they are these\n'
    'namespace jet2::device::word {\n'
    + ''.join(f'static_assert({ours} == {theirs});\n' for ours, theirs in (
        ('kPsAlphaInputs0', 'RS_PSALPHAINPUTS0'), ('kPsFinalAbcd', 'RS_PSFINALABCD'), ('kPsFinalEfg', 'RS_PSFINALEFG'),
        ('kPsConstant0', 'RS_PSCONSTANT0'), ('kPsAlphaOutputs0', 'RS_PSALPHAOUTPUTS0'),
        ('kPsRgbInputs0', 'RS_PSRGBINPUTS0'), ('kPsFinalConstant0', 'RS_PSFINALCONSTANT0'),
        ('kPsFinalConstant1', 'RS_PSFINALCONSTANT1'), ('kPsRgbOutputs0', 'RS_PSRGBOUTPUTS0'),
        ('kPsCombinerCount', 'RS_PSCOMBINERCOUNT'), ('kPsDotMapping', 'RS_PSDOTMAPPING'),
        ('kPsInputTexture', 'RS_PSINPUTTEXTURE'), ('kZFunc', 'RS_ZFUNC'), ('kAlphaFunc', 'RS_ALPHAFUNC'),
        ('kAlphaBlendEnable', 'RS_ALPHABLENDENABLE'), ('kAlphaTestEnable', 'RS_ALPHATESTENABLE'),
        ('kAlphaRef', 'RS_ALPHAREF'), ('kSrcBlend', 'RS_SRCBLEND'), ('kDestBlend', 'RS_DESTBLEND'),
        ('kZWriteEnable', 'RS_ZWRITEENABLE'), ('kColorWriteEnable', 'RS_COLORWRITEENABLE'),
        ('kStencilZFail', 'RS_STENCILZFAIL'), ('kStencilPass', 'RS_STENCILPASS'), ('kStencilFunc', 'RS_STENCILFUNC'),
        ('kStencilRef', 'RS_STENCILREF'), ('kStencilMask', 'RS_STENCILMASK'),
        ('kStencilWriteMask', 'RS_STENCILWRITEMASK'), ('kBlendOp', 'RS_BLENDOP'), ('kBlendColor', 'RS_BLENDCOLOR'),
        ('kFogEnable', 'RS_FOGENABLE'), ('kFogTableMode', 'RS_FOGTABLEMODE'), ('kFogStart', 'RS_FOGSTART'),
        ('kFogEnd', 'RS_FOGEND'), ('kFogDensity', 'RS_FOGDENSITY'), ('kRangeFogEnable', 'RS_RANGEFOGENABLE'),
        ('kLighting', 'RS_LIGHTING'), ('kSpecularEnable', 'RS_SPECULARENABLE'), ('kLocalViewer', 'RS_LOCALVIEWER'),
        ('kColorVertex', 'RS_COLORVERTEX'), ('kSpecularMaterialSource', 'RS_SPECULARMATERIALSOURCE'),
        ('kEmissiveMaterialSource', 'RS_EMISSIVEMATERIALSOURCE'), ('kAmbient', 'RS_AMBIENT'),
        ('kPsTextureModes', 'RS_PSTEXTUREMODES'), ('kFogColor', 'RS_FOGCOLOR'), ('kFillMode', 'RS_FILLMODE'),
        ('kNormalizeNormals', 'RS_NORMALIZENORMALS'), ('kZEnable', 'RS_ZENABLE'),
        ('kStencilEnable', 'RS_STENCILENABLE'), ('kStencilFail', 'RS_STENCILFAIL'), ('kCullMode', 'RS_CULLMODE'),
        ('kTextureFactor', 'RS_TEXTUREFACTOR'), ('kZBias', 'RS_ZBIAS'), ('kAddressU', 'TSS_ADDRESSU'),
        ('kMipMapLodBias', 'TSS_MIPMAPLODBIAS'), ('kMaxAnisotropy', 'TSS_MAXANISOTROPY'),
        ('kAlphaKill', 'TSS_ALPHAKILL'), ('kColorOp', 'TSS_COLOROP'), ('kResultArg', 'TSS_RESULTARG'),
        ('kTextureTransformFlags', 'TSS_TEXTURETRANSFORMFLAGS'), ('kBumpEnvMat00', 'TSS_BUMPENVMAT00'),
        ('kBumpEnvLOffset', 'TSS_BUMPENVLOFFSET'), ('kTexCoordIndex', 'TSS_TEXCOORDINDEX'),
        ('kBorderColor', 'TSS_BORDERCOLOR')))
    + '}\nstatic_assert(jet2::device::kPreparedRenderWords == RS_MAX);\n\n'
)

# How DrawPlaced asks: the mode (parts, full, check), and check mode's two runs and their comparison.
PARTS_DRAW = """// [jet2/port] JET2_PREPARE=check: the draw made by parts, then with every part made again, and the two compared (the
// full one is what is drawn)
__attribute__((noinline)) static bool PrepareChecked(uint16_t attributes, Place place, DrawRecord & r) {
	jet2::device::PreparedParts & parts = jet2::device::prepared_parts;
	if (parts.check_frame != jet2::device::frame()) parts.check_frame = jet2::device::frame(), parts.check_draw = 0;
	const uint32_t draw = parts.check_draw++;
	const bool made = Prepare(attributes, place, r);
	static DrawRecord byParts;
	static uint8_t vertexByParts[std::max(sizeof(ProgramConstants), sizeof(FixedConstants))];
	static PixelConstants pixelByParts;
	if (made) {
		byParts = r;
		memcpy(vertexByParts, r.draw.vertexConstants, r.draw.vertexConstantBytes);
		pixelByParts = s_pixelConstants;
	}
	const jet2::device::PrepareCensus census = parts.census;
	parts.everything_changed();
	const bool full = Prepare(attributes, place, r);
	parts.census = census;
	if (!full) return false;
	int byte = -1;
	const char * field = made ? jet2::device::prepared_difference(byParts, r) : "failed by parts";
	if (!field) {
		byte = jet2::device::first_differing_byte(vertexByParts, r.draw.vertexConstants, r.draw.vertexConstantBytes);
		if (byte >= 0) field = "vertex constants byte";
	}
	if (!field) {
		byte = jet2::device::first_differing_byte(&pixelByParts, r.draw.pixelConstants, r.draw.pixelConstantBytes);
		if (byte >= 0) field = "pixel constants byte";
	}
	parts.compared++;
	if (field && parts.differing++ < 8)
		HostLog("device: prepare check differs, frame %u draw %u: %s %d", parts.check_frame, draw, field, byte);
	return true;
}

static bool PrepareDraw(uint16_t attributes, Place place, DrawRecord & r) {
	jet2::device::PreparedParts & parts = jet2::device::prepared_parts;
	parts.prepared_a_draw();
	parts.few_words = jet2::device::scalar_compare.on();
	if (parts.mode != jet2::device::PrepareMode::kParts) {
		if (parts.mode == jet2::device::PrepareMode::kCheck) return PrepareChecked(attributes, place, r);
		parts.everything_changed();
	}
	return Prepare(attributes, place, r);
}

"""

PARTS_MARK_SCENE = '\tjet2::device::prepared_parts.changed(jet2::device::kPartGeometry);   // [jet2/port] a scene target\n'
PARTS_MARK_DEFAULTS = 'jet2::device::prepared_parts.changed(jet2::device::kPartDefaults);'

PARTS = [
    before('device.cpp', 'static bool Prepare(uint16_t attributes, Place place, DrawRecord & r) {\n', PARTS_ASSERTS,
           'the numbers of the state words'),
    # the viewport, the scissor and the header's screen fields: made again when what they are made from changed
    before('device.cpp', '\td.viewport[0] = d.viewport[1] = 0;\n',
           '\t// [jet2/port] The viewport, the scissor and the header\'s screen fields are made again only when what they\n'
           '\t// are made from changed (jet2/port/device/prepare_parts.h); else the record and jet2_screen keep them\n'
           '\tstatic VertexHeader jet2_screen;\n'
           '\tuint32_t jet2_geometry[12];\n'
           '\tstatic_assert(sizeof s_viewport == 6 * 4, "[jet2/port] the viewport\'s six words");\n'
           '\tjet2_geometry[0] = (uint32_t)(uintptr_t)b.colour;\n'
           '\tjet2_geometry[1] = s_targetEpoch;\n'
           '\tjet2_geometry[2] = place;\n'
           '\tmemcpy(&jet2_geometry[3], &s_viewport, sizeof s_viewport);\n'
           '\tmemcpy(&jet2_geometry[9], &s_wideScale, 4);\n'
           '\tmemcpy(&jet2_geometry[10], &s_placeMove, 4);\n'
           '\tjet2_geometry[11] = (uint32_t)s_renderTarget->Data;\n'
           '\tif (jet2::device::prepared_parts.geometry(jet2_geometry)) {\n', 'its inputs'),
    ('device.cpp', '\n\tVertexShaderObject * object = CurrentProgramObject();\n\tbool programmed = object && '
     '!object->program.empty();\n\tbool transformed = !object && (s_vertexHandle & 0xE) == 4;\n\n\tVertexHeader & head '
     '= programmed ? s_programConstants.head : s_fixedConstants.head;\n',
     '\tVertexHeader & head = jet2_screen;\n', 1, 'the header of the geometry, kept'),
    after('device.cpp', '\thead.depthRange[3] = 1.0f / b.colour->hostHeight;\n',
          '\t}\n'
          '\tVertexShaderObject * object = CurrentProgramObject();\n'
          '\tbool programmed = object && !object->program.empty();\n'
          '\tbool transformed = !object && (s_vertexHandle & 0xE) == 4;\n\n'
          '\tVertexHeader & head = programmed ? s_programConstants.head : s_fixedConstants.head;\n'
          '\tstatic_assert(offsetof(VertexHeader, reverse) == 48, "[jet2/port] screen, screenView, depthRange");\n'
          '\tif (jet2::device::prepared_parts.copy_screen(programmed)) memcpy(&head, &jet2_screen, offsetof(VertexHeader, reverse));\n',
          'the shader now, and its copy of the header'),
    ('device.cpp', 'memcpy(head.defaults, s_vertexData, sizeof head.defaults);',
     'if (jet2::device::prepared_parts.copy_defaults(programmed))\n\t\tmemcpy(head.defaults, s_vertexData, sizeof head.defaults);',
     1, 'copied when the vertex data changed'),
    after('device.cpp', 'if (lastShader && k == last) return lastShader;\n', PARTS_FIXED_SHADER,
          'the fixed pipeline\'s shader of a key asked before'),
    # the pixel key and its shader
    after('device.cpp', 'static PixelKey last;\n\tstatic gpu::Shader * lastShader;\n', PARTS_PIXEL_SHADER,
          'the lookup of a key that changed'),
    ('device.cpp', 'MakePixelKey(pixelKey, s_pixelShader != nullptr, dimensions);\n\tgpu::Shader * pixel = '
     'PixelShader(pixelKey);\n\tif (!pixel) return false;\n',
     'static gpu::Shader * jet2_pixel;\n'
     '\tconst uint32_t jet2_keyInputs[6] = { s_pixelShader != nullptr, (uint32_t)dimensions[0], (uint32_t)dimensions[1],\n'
     '\t                                     (uint32_t)dimensions[2], (uint32_t)dimensions[3],\n'
     '\t                                     (uint32_t)g_hostHdr | (uint32_t)g_options.noFog << 1 };\n'
     '\tif (jet2::device::prepared_parts.pixel_key(jet2_keyInputs)) {\n'
     '\t\tMakePixelKey(pixelKey, s_pixelShader != nullptr, dimensions);\n'
     '\t\tjet2_pixel = PixelShader(pixelKey);\n'
     '\t\tif (!jet2_pixel) {\n'
     '\t\t\tjet2::device::prepared_parts.pixel_key_failed();\n'
     '\t\t\treturn false;\n'
     '\t\t}\n'
     '\t}\n'
     '\tgpu::Shader * pixel = jet2_pixel;\n', 1, 'made again when the words or these inputs changed'),
    # the pixel constants: the comparison of their inputs only when one of them may have changed
    before('device.cpp', '\tstatic struct PixelInputs {\n',
           '\t// [jet2/port] their inputs are read again only when a state word of theirs or a texture\'s scale or blur '
           'changed\n'
           '\tuint32_t jet2_scales[16];\n'
           '\tstatic_assert(sizeof scales == 32 && sizeof blur == 32, "[jet2/port] sixteen floats");\n'
           '\tmemcpy(jet2_scales, scales, 32);\n'
           '\tmemcpy(jet2_scales + 8, blur, 32);\n'
           '\tif (jet2::device::prepared_parts.pixel_constants(jet2_scales)) {\n', 'the part'),
    before('device.cpp', '\td.pixelConstants = &s_pixelConstants;\n', '\t}\n', 'its end'),
    # each stage's sampler, and the fixed state
    ('device.cpp', 'if (views[i]) d.samplers[i] = SamplerOf(i, smooth[i], hd[i]);',
     'if (views[i] && jet2::device::prepared_parts.sampler(i, (uint32_t)smooth[i] | (uint32_t)hd[i] << 1 |\n'
     '\t\t                                                       (uint32_t)g_options.anisotropy << 2))\n'
     '\t\t\td.samplers[i] = SamplerOf(i, smooth[i], hd[i]);', 1, 'a sampler'),
    ('device.cpp', 'FixedState(b.depth != nullptr, programmed, d);',
     'if (jet2::device::prepared_parts.fixed_state((uint32_t)(b.depth != nullptr) | (uint32_t)programmed << 1 |\n'
     '\t                                              (uint32_t)s_backdrop << 2))\n'
     '\t\tFixedState(b.depth != nullptr, programmed, d);\n'
     '\telse\n'
     '\t\td.state.topology = {};   // as FixedState leaves it', 1, 'the fixed state'),
    # DrawPlaced asks by the mode
    before('device.cpp', 'static void DrawPlaced(Place place, uint16_t attributes, gpu::Topology topology, '
           'gpu::Geometry * geometry, UINT vertexCount,\n', PARTS_DRAW, 'parts, full or check'),
    ('device.cpp', 'bool prepared = Prepare(attributes, passes[i], r);',
     'bool prepared = PrepareDraw(attributes, passes[i], r);', 1, 'the draw'),
    ('device.cpp', 'prepared = Prepare(attributes, passes[i], r);\n',
     'prepared = PrepareDraw(attributes, passes[i], r);\n', 1, 'the draw again, at the picture\'s size'),
    # the inputs that no comparison sees, marked where they are written
    after('device.cpp', 's_sceneTargets.erase(t->Data);\n', PARTS_MARK_SCENE, 'a new texture'),
    after('device.cpp', 's_sceneTargets.erase((size_t)host->memory);\n', PARTS_MARK_SCENE, 'a texture let go'),
    after('device.cpp', 'if (usage & 1) s_sceneTargets[(*out)->Data] = true;   // D3DUSAGE_RENDERTARGET\n', PARTS_MARK_SCENE,
          'a render target made'),
    after('device.cpp', 'for (int i = 0; i < 4; i++) s_vertexData[3][i] = 1;\n', '\t' + PARTS_MARK_DEFAULTS + '\n',
          'the first vertex data'),
    after('device.cpp', 'v[0] = a; v[1] = b; v[2] = c; v[3] = d;\n', '\t' + PARTS_MARK_DEFAULTS + '\n',
          'SetVertexData'),
    before('device.cpp', 'if (!(attributes & 1 << 3)) GxmSet(s_vertexData[3], white, 16);',
           'const uint32_t jet2_before = s_gxmState;\n\t', 'SetVertexShader writes the fixed pipeline\'s colours'),
    after('device.cpp', 'if (!(attributes & 1 << 8)) GxmSet(s_vertexData[8], black, 16);',
          '\n\tif (s_gxmState != jet2_before) ' + PARTS_MARK_DEFAULTS, 'and marks them when they changed'),
]

# They change text the GXM list brings in (GxmSet, the generations), so they are AFTER_GXM's.
AFTER_GXM += PARTS

# The pixel shader of a state seen before, by the words it is made from (pixel_key_memo.h): the pixel key is changed
# some 600 times a frame between few states. These change text PARTS brings in, so they come after it.
PIXEL_MEMO = [
    ('device.cpp',
     '\t\tMakePixelKey(pixelKey, s_pixelShader != nullptr, dimensions);\n'
     '\t\tjet2_pixel = PixelShader(pixelKey);\n'
     '\t\tif (!jet2_pixel) {\n'
     '\t\t\tjet2::device::prepared_parts.pixel_key_failed();\n'
     '\t\t\treturn false;\n'
     '\t\t}\n',
     '\t\t// [jet2/port] a state seen before has its shader found by the words it is made from (pixel_key_memo.h); '
     'not in a full\n\t\t// pass, which the parts are checked against, nor while drawing is dumped, which reads the key\n'
     '\t\tstatic jet2::device::PixelKeyMemo jet2_memo;\n'
     '\t\tconst bool jet2_ask = jet2::device::pixel_memo.on() && jet2::device::prepared_parts.memos() && !Dumping();\n'
     '\t\tconst uint32_t * jet2_render = reinterpret_cast<const uint32_t *>(D3D__RenderState);\n'
     '\t\tconst uint32_t * jet2_stages = reinterpret_cast<const uint32_t *>(&D3D__TextureState[0][0]);\n'
     '\t\tstatic jet2::device::PixelDigestMemo jet2_digests;\n'
     '\t\tconst bool jet2_byDigest = jet2::device::digest_memo.on();\n'
     '\t\tjet2::device::PixelDigest jet2_digest;\n'
     '\t\tconst void * jet2_known = nullptr;\n'
     '\t\tif (jet2_ask && jet2_byDigest) {\n'
     '\t\t\tjet2_digest = jet2::device::pixel_key_digest(jet2_render, jet2_stages, jet2_keyInputs);\n'
     '\t\t\tjet2_known = jet2_digests.find(jet2_digest);\n'
     '\t\t} else if (jet2_ask)\n'
     '\t\t\tjet2_known = jet2_memo.find(jet2_render, jet2_stages, jet2_keyInputs);\n'
     '\t\tif (jet2_known) {\n'
     '\t\t\tjet2_pixel = static_cast<gpu::Shader *>(const_cast<void *>(jet2_known));\n'
     '\t\t} else {\n'
     '\t\t\tMakePixelKey(pixelKey, s_pixelShader != nullptr, dimensions);\n'
     '\t\t\tjet2_pixel = PixelShader(pixelKey);\n'
     '\t\t\tif (!jet2_pixel) {\n'
     '\t\t\t\tjet2::device::prepared_parts.pixel_key_failed();\n'
     '\t\t\t\treturn false;\n'
     '\t\t\t}\n'
     '\t\t\tif (jet2_ask && jet2_byDigest) jet2_digests.put(jet2_digest, jet2_pixel);\n'
     '\t\t\telse if (jet2_ask) jet2_memo.put(jet2_render, jet2_stages, jet2_keyInputs, jet2_pixel);\n'
     '\t\t}\n', 1, 'a state seen before costs one compare'),
    ('device.cpp', '\tparts.everything_changed();\n\tconst bool full = Prepare(attributes, place, r);\n',
     '\tparts.everything_changed();\n\tparts.full_pass = true;\n\tconst bool full = Prepare(attributes, place, r);\n'
     '\tparts.full_pass = false;\n', 1, 'the full run asks no memo'),
    before('device.cpp', 'static bool Prepare(uint16_t attributes, Place place, DrawRecord & r) {\n',
           '// [jet2/port] pixel_key_memo.h holds a stage\'s words 11 to 21: MakePixelKey reads these of them\n'
           + ''.join(f'static_assert({name} >= TSS_ALPHAKILL && {name} <= TSS_TEXTURETRANSFORMFLAGS);\n' for name in (
               'TSS_COLORARG0', 'TSS_COLORARG1', 'TSS_COLORARG2', 'TSS_ALPHAOP', 'TSS_ALPHAARG0', 'TSS_ALPHAARG1',
               'TSS_ALPHAARG2'))
           + 'static_assert(TSS_TEXTURETRANSFORMFLAGS - TSS_ALPHAKILL == 10);\n\n', 'the words the memo holds'),
]
AFTER_GXM += PIXEL_MEMO

# What every draw paid beside its parts, found the short way (JET2_M33_PREPARE, one switch for them all).
PREPARE_FAST = [
    # CurrentTargets is asked twice a draw: the compare of the draw before in line, the search (which inlines the
    # making of targets, and saves registers for it) a call
    ('device.cpp',
     'static Bound CurrentTargets() {\n\tstatic Bound bound;\n\tstatic struct { const XPixelContainer * colour, * depth; '
     'size_t colourData; DWORD colourFormat, colourSize; size_t depthData; unsigned epoch; } of;\n',
     'static Bound jet2_bound;\n'
     'static struct { const XPixelContainer * colour, * depth; size_t colourData; DWORD colourFormat, colourSize; '
     'size_t depthData; unsigned epoch; } jet2_boundOf;\n'
     'static Bound FindTargets();\n'
     '// [jet2/port] the draw before\'s targets while its surfaces are as they were; else FindTargets, which checks it all\n'
     'static inline __attribute__((always_inline)) Bound CurrentTargets() {\n'
     '\tconst XPixelContainer * c = s_renderTarget, * d = s_depthStencil;\n'
     '\tif (jet2::device::prepare_fast.on() && jet2_boundOf.colour == c && jet2_boundOf.depth == d &&\n'
     '\t    jet2_boundOf.colourData == c->Data && jet2_boundOf.colourFormat == c->Format && jet2_boundOf.colourSize == c->Size &&\n'
     '\t    jet2_boundOf.depthData == (d ? d->Data : 0) && jet2_boundOf.epoch == s_targetEpoch)\n'
     '\t\treturn jet2_bound;\n'
     '\treturn FindTargets();\n'
     '}\n'
     'static __attribute__((noinline)) Bound FindTargets() {\n'
     '\tBound & bound = jet2_bound;\n'
     '\tauto & of = jet2_boundOf;\n', 1, 'found once a target, asked in line'),
    ('device.cpp', 's_placeMove = 0;\n\tif (s_wideScale >= 1.0f || !count || !CurrentTargets().colour->wide) return PLACE_MIDDLE;\n'
     '\tif (count <= 24 && TitleDraw())',
     's_placeMove = 0;\n'
     '\t// [jet2/port] every path below answers this for a larger draw; its targets Prepare finds right after\n'
     '\tif (count > 24 && jet2::device::prepare_fast.on()) return PLACE_MIDDLE;\n'
     '\tif (s_wideScale >= 1.0f || !count || !CurrentTargets().colour->wide) return PLACE_MIDDLE;\n'
     '\tif (count <= 24 && TitleDraw())', 1, 'most draws are larger than any the title or a bar moves'),
    # the constants' generation: the header's screen fields by the serial of their content, not 64 bytes of them
    after('device.cpp', '\thead.depthRange[3] = 1.0f / b.colour->hostHeight;\n',
          '\t// [jet2/port] a serial for the content of the screen\'s fields, which the constants\' generation compares\n'
          '\tif (jet2::device::words_differ(jet2_screenWas, &jet2_screen, sizeof jet2_screenWas)) {\n'
          '\t\tmemcpy(jet2_screenWas, &jet2_screen, sizeof jet2_screenWas);\n'
          '\t\tjet2_screenSerial++;\n'
          '\t}\n', 'when they are made again'),
    after('device.cpp', 'static VertexHeader jet2_screen;\n',
          '\tstatic float jet2_screenWas[12];   // [jet2/port] screen, screenView, depthRange\n'
          '\tstatic uint32_t jet2_screenSerial;\n', 'their serial'),
    ('device.cpp', 'memcpy(key.head, &head, sizeof key.head);',
     '// [jet2/port] by the serial and the reversed depth alone: the other fields are the screen\'s, copied above\n'
     '\t\tstatic bool jet2_bySerialLast;\n'
     '\t\tconst bool jet2_bySerial = jet2::device::prepare_fast.on();\n'
     '\t\tif (jet2_bySerial) {\n'
     '\t\t\tmemcpy(&key.head[0], &jet2_screenSerial, 4);\n'
     '\t\t\tmemcpy(&key.head[1], head.reverse, sizeof head.reverse);\n'
     '\t\t} else\n'
     '\t\t\tmemcpy(key.head, &head, sizeof key.head);', 1, 'a key of three registers'),
    ('device.cpp', 'if (jet2::device::words_differ(&key, &last, sizeof key)) {\n\t\t\tlast = key;\n\t\t\ts_gxmVertexGeneration++;',
     'if (jet2_bySerial != jet2_bySerialLast || (jet2_bySerial && jet2::device::scalar_compare.on()\n'
     '\t\t\t? jet2::device::words_differ_few<12>(&key, &last)\n'
     '\t\t\t: jet2::device::words_differ(&key, &last, jet2_bySerial ? 48 : sizeof key))) {\n'
     '\t\t\tjet2_bySerialLast = jet2_bySerial;\n\t\t\tlast = key;\n\t\t\ts_gxmVertexGeneration++;', 1,
     'and compared as such'),
    # the stride of a fetched vertex: four floats an attribute
    ('device.cpp', 'UINT indexCount) {\n\tUINT width = 0;\n\tfor (int i = 0; i < 16; i++)\n\t\tif (attributes & (1 << i)) width += 4;\n',
     'UINT indexCount) {\n\tUINT width = 0;\n'
     '\tif (jet2::device::prepare_fast.on()) width = 4u * (UINT)__builtin_popcount(attributes);   // [jet2/port]\n'
     '\telse\n'
     '\tfor (int i = 0; i < 16; i++)\n\t\tif (attributes & (1 << i)) width += 4;\n', 1, 'counted, not looped over'),
]
AFTER_GXM += PREPARE_FAST

# The fixed pipeline's key compared in core registers (compare.h words_differ_few); after PARTS, whose text it changes.
AFTER_GXM.append(
    ('device.cpp', 'uint32_t fixed[4], attributes;\n\tbool operator==(const FixedKey & o) const { return '
     '!jet2::device::words_differ(this, &o, sizeof *this); }',
     'uint32_t fixed[4], attributes;\n\tbool operator==(const FixedKey & o) const {\n'
     '\t\t// [jet2/port] without a move from a NEON register (JET2_M33_SCALAR)\n'
     '\t\treturn jet2::device::scalar_compare.on() ? !jet2::device::words_differ_few<5>(this, &o)\n'
     '\t\t                                           : !jet2::device::words_differ(this, &o, sizeof *this);\n'
     '\t}', 1, 'the fixed pipeline\'s key'))

# Prepare's textures loop waits for each bound texture's header (the game's memory) and its entry of the 1024-entry
# memo. SetTexture is played a few records before the draw, so it asks for both then (JET2_M33_TEXAHEAD); the memo's
# entries lie on lines of their own, so one is two lines and not three.
TEXTURE_AHEAD = [
    before('device.cpp', 'void __stdcall D3DDevice_SetTexture(DWORD stage, XPixelContainer * texture) {',
           '// [jet2/port] defined with s_textureMemo below\n'
           'static void jet2_ask_texture(const XPixelContainer * texture);\n', 'the memo\'s lines asked for'),
    ('device.cpp', 'if (stage < 4) s_textures[stage] = texture;',
     'if (stage < 4) {\n'
     '\t\ts_textures[stage] = texture;\n'
     '\t\tif (texture && jet2::device::texture_ahead.on()) jet2_ask_texture(texture);   // [jet2/port]\n'
     '\t}', 1, 'the texture asked for ahead'),
    ('device.cpp', 'struct TextureMemo {', 'struct alignas(32) TextureMemo {   // [jet2/port] two lines an entry', 1,
     'the memo\'s entries on their own lines'),
    after('device.cpp', 'static TextureMemo s_textureMemo[1024];\n',
          '// [jet2/port] the header of the texture and its memo entry, as Prepare will read them: hints only\n'
          'static void jet2_ask_texture(const XPixelContainer * texture) {\n'
          '\t__builtin_prefetch(texture);\n'
          '\tconst TextureMemo & memo = s_textureMemo[((size_t)texture >> 4 ^ (size_t)texture >> 12) & 1023];\n'
          '\t__builtin_prefetch(&memo.texture);\n'
          '\t__builtin_prefetch(&memo.host);\n'
          '}\n', 'the memo\'s lines asked for'),
]
AFTER_GXM += TEXTURE_AHEAD

# What the renderer is told of a draw's parts, so that it takes to its encode thread only what changed (gxm/packets.h):
# a number for the viewport and scissor, for the state and for each sampler where Prepare makes them, and every write of
# the programmed vertex block marked by its rows. Rows 3 (the reversed depth), 78 and 79 (c58 and c59) are written
# for every draw and compared instead. These change text PARTS and PREPARE_FAST bring in, so they come after them.
PACKETS = [
    after('device.cpp', '\thead.depthRange[3] = 1.0f / b.colour->hostHeight;\n',
          '\td.viewGeneration = ++s_gxmParts;   // [jet2/port] the viewport and scissor are made here\n',
          'the viewport and scissor made again'),
    ('device.cpp', 'd.samplers[i] = SamplerOf(i, smooth[i], hd[i]);',
     '{\n\t\t\td.samplers[i] = SamplerOf(i, smooth[i], hd[i]);\n'
     '\t\t\td.samplerGeneration[i] = ++s_gxmParts;\n\t\t\t}', 1, 'a sampler made again'),
    ('device.cpp', '\t\tFixedState(b.depth != nullptr, programmed, d);\n',
     '\t{\n\t\tFixedState(b.depth != nullptr, programmed, d);\n\t\td.stateGeneration = ++s_gxmParts;\n\t}\n', 1,
     'the fixed state made again'),
    ('device.cpp', 'memcpy(&head, &jet2_screen, offsetof(VertexHeader, reverse));',
     '{\n\t\tmemcpy(&head, &jet2_screen, offsetof(VertexHeader, reverse));\n'
     '\t\tif (programmed) jet2_gxm_constant_rows(0, 3);\n\t}', 1, "the header's screen fields, marked"),
    ('device.cpp', 'if (jet2::device::prepared_parts.copy_defaults(programmed))\n'
     '\t\tmemcpy(head.defaults, s_vertexData, sizeof head.defaults);',
     'if (jet2::device::prepared_parts.copy_defaults(programmed)) {\n'
     '\t\tmemcpy(head.defaults, s_vertexData, sizeof head.defaults);\n'
     '\t\tif (programmed) jet2_gxm_constant_rows(4, 16);\n\t}', 1, "the header's vertex data, marked"),
    ('device.cpp', 'if (rows.count) memcpy(s_programConstants.c[rows.first], s_constants[rows.first], rows.count * 16);',
     'if (rows.count) {\n\t\t\tmemcpy(s_programConstants.c[rows.first], s_constants[rows.first], rows.count * 16);\n'
     '\t\t\tjet2_gxm_constant_rows(sizeof(VertexHeader) / 16 + rows.first, rows.count);\n\t\t}', 1,
     'the registers written, marked'),
    before('device.cpp', '\t\td.vertexConstants = &s_programConstants;\n',
           '\t\tstatic bool jet2_marked;   // [jet2/port] the block is told to the renderer once\n'
           '\t\tif (!jet2_marked) {\n'
           '\t\t\tjet2_marked = true;\n'
           '\t\t\tstatic_assert(sizeof(VertexHeader) == 20 * 16, "[jet2/port] c[] starts at row 20");\n'
           '\t\t\tstatic const unsigned jet2_compared[3] = { 3, 20 + 58, 20 + 59 };\n'
           '\t\t\tjet2_gxm_constant_block(&s_programConstants, sizeof s_programConstants, jet2_compared, 3);\n'
           '\t\t}\n', 'the programmed block'),
]
AFTER_GXM += PACKETS

# The fixed pipeline's lit block copied every light, the material and the ambient colour into the constants at every lit
# draw, and its matrices were made again after any change of state. Writes of lights and material, and of transforms,
# are counted apart: the block stands while its count and the states it reads stand (JET2_M33_FIXED). The setters'
# lines are the gxm renderer's (GxmSet).
_COUNTED = ('{\n\t\tconst uint32_t jet2_before = s_gxmState;\n\t\t%s\n'
            '\t\tif (s_gxmState != jet2_before) s_jet2_%sWrites++;\n\t}')
FIXED_MEMO = [
    after('device.cpp', 'static XMaterial s_material;\n',
          '// [jet2/port] writes of lights and material, and of transforms, counted apart (JET2_M33_FIXED)\n'
          'static uint32_t s_jet2_lightWrites = 1, s_jet2_transformWrites = 1;\n', 'their counts'),
    ('device.cpp', 'for (int i = 0; i < 4; i++) s_material.Diffuse[i] = 1;\n\ts_gxmState++;',
     'for (int i = 0; i < 4; i++) s_material.Diffuse[i] = 1;\n\ts_gxmState++;\n\ts_jet2_lightWrites++;\n'
     '\ts_jet2_transformWrites++;', 1, 'the initialiser writes both'),
    ('device.cpp', 's_lightOn[index] = enable != 0;\n\t\ts_gxmState++;',
     's_lightOn[index] = enable != 0;\n\t\ts_gxmState++;\n\t\ts_jet2_lightWrites++;', 1, 'a light on or off'),
    ('device.cpp', 'if (index < 32) GxmSet(&s_lights[index], light, sizeof(XLight));',
     'if (index < 32) ' + _COUNTED % ('GxmSet(&s_lights[index], light, sizeof(XLight));', 'light'), 1,
     'a light written'),
    ('device.cpp', 'GxmSet(&s_material, material, sizeof s_material);',
     _COUNTED % ('GxmSet(&s_material, material, sizeof s_material);', 'light'), 1, 'the material written'),
    ('device.cpp', 'GxmSet(&s_transforms[state], matrix, sizeof(XMatrix));',
     _COUNTED % ('GxmSet(&s_transforms[state], matrix, sizeof(XMatrix));', 'transform'), 1, 'a transform written'),
    ('device.cpp', 'int count = 0;\n\t\t\t\tfor (int i = 0; i < 32 && count < 8; i++) {',
     '// [jet2/port] the lights, the material and the ambient colour are in vc while none of them was written, with\n'
     '\t\t\t\t// the two words of fixed they give\n'
     '\t\t\t\tstatic uint32_t jet2_litWrites, jet2_litAmbient, jet2_litSources, jet2_litBits0, jet2_litBits3;\n'
     '\t\t\t\tconst uint32_t jet2_sources = (rs[RS_DIFFUSEMATERIALSOURCE] & 3) | (rs[RS_AMBIENTMATERIALSOURCE] & 3) << 2 |\n'
     '\t\t\t\t                              (rs[RS_SPECULARMATERIALSOURCE] & 3) << 4 | (rs[RS_EMISSIVEMATERIALSOURCE] & 3) << 6;\n'
     '\t\t\t\tif (jet2::device::fixed_memo.on() && jet2::device::prepared_parts.memos() &&\n'
     '\t\t\t\t    jet2_litWrites == s_jet2_lightWrites && jet2_litAmbient == rs[RS_AMBIENT] && jet2_litSources == jet2_sources) {\n'
     '\t\t\t\t\tfixed[0] |= jet2_litBits0;\n'
     '\t\t\t\t\tfixed[3] |= jet2_litBits3;\n'
     '\t\t\t\t} else {\n'
     '\t\t\t\tint count = 0;\n\t\t\t\tfor (int i = 0; i < 32 && count < 8; i++) {', 1, 'the lit block kept'),
    ('device.cpp', 'Unpack(rs[RS_AMBIENT], vc.ambient);\n\t\t\t\td.vertexConstantBytes = sizeof(FixedConstants);',
     'Unpack(rs[RS_AMBIENT], vc.ambient);\n'
     '\t\t\t\tjet2_litWrites = s_jet2_lightWrites;\n'
     '\t\t\t\tjet2_litAmbient = rs[RS_AMBIENT];\n'
     '\t\t\t\tjet2_litSources = jet2_sources;\n'
     '\t\t\t\tjet2_litBits0 = (uint32_t)count << 8;\n'
     '\t\t\t\tjet2_litBits3 = fixed[3];\n'
     '\t\t\t\t}\n'
     '\t\t\t\td.vertexConstantBytes = sizeof(FixedConstants);', 1, 'what was copied'),
    ('device.cpp', 'if (jet2_matrices != s_gxmState) {\n\t\t\tjet2_matrices = s_gxmState;',
     'static uint32_t jet2_matricesWritten;\n'
     '\t\t\tconst bool jet2_memos = jet2::device::prepared_parts.memos();\n'
     '\t\t\tif (!jet2_memos || (jet2::device::fixed_memo.on() ? jet2_matricesWritten != s_jet2_transformWrites\n'
     '\t\t\t                                                  : jet2_matrices != s_gxmState)) {\n'
     '\t\t\tjet2_matrices = s_gxmState;\n'
     '\t\t\tjet2_matricesWritten = s_jet2_transformWrites;', 1, 'the matrices after a transform was written'),
]
AFTER_GXM += FIXED_MEMO

HOST_EDITS = (TARGET_MAPS + BOOST + TEXTURES + MEMO + GEOMETRY + FETCH + COUNTERS + DRAW_PATH + PLACEMENT +
              ADDRESS_CHECK + KEPT_HOT + PER_DRAW + PACING +
              AFTER_GXM)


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
