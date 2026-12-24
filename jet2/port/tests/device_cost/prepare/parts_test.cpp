// The patched host/device.cpp's Prepare on the PC, parts against full. This file includes the patched
// device.cpp that write_patched.py writes outside the repository, so it can set its statics and call PrepareDraw; a
// fake GPU and a few stand-ins fill what Prepare reaches outside that file. run.sh builds and runs it.
//
// A random sequence of changes to everything Prepare reads, with a draw after each. The mode is check, so every draw
// is prepared by parts and then in full, and the two records and constants are compared (PrepareChecked). On top:
// the same constants generation must always mean the same bytes. With BASELINE (scratch use: a copy patched without the
// parts), Prepare is called instead and a line a draw written, which the third argument also asks of this build.
#include "device.cpp"

#include <stdio.h>
#include <stdlib.h>

#include <random>
#include <utility>
#include <vector>

#include "state_words.h"

// ---- what device.cpp takes from other files ------------------------------------------------------------------------

HostOptions g_options;

void HostLog(const char * format, ...) {
	va_list args;
	va_start(args, format);
	vfprintf(stderr, format, args);
	va_end(args);
	fputc('\n', stderr);
}

static uint32_t Mix32(uint32_t v) { return (v ^ (v >> 7)) * 2654435761u; }

// Textures of the stages that are no render target: all of it from the texture's own words.
bool HostGetTexture(const XPixelContainer * t, HostTexture & out) {
	const uint32_t h = Mix32(Mix32((uint32_t)t->Data) ^ t->Format);
	if (h % 11 == 0) return false;
	out.texture = (gpu::Texture *)(uintptr_t)t->Data;
	out.scaleU = (h & 3) ? 1.0f : 1.0f / 256;
	out.scaleV = (h & 3) ? 1.0f : 1.0f / 128;
	out.dimension = (h & 4) ? 2 : 3;
	out.hd = (h & 24) == 8;
	return true;
}

// the GXM renderer's (gxm/gpu_gxm.h), which the patched Watch calls around CreateGeometry
extern "C" void jet2_gxm_vertex_types(const unsigned char *, unsigned) {}
extern "C" void jet2_gxm_geometry_topology(unsigned, unsigned) {}
extern "C" unsigned jet2_gxm_geometry_bytes(unsigned float4_bytes) { return float4_bytes; }

// Its encode thread's copy of the programs' constant block (gxm/packets.h), kept as its writer keeps it: all of the
// block at its first draw, then the rows marked since, and the compared rows.
namespace {
struct KeptBlock {
	const uint8_t * block = nullptr;
	std::vector<uint8_t> kept;
	std::vector<std::pair<unsigned, unsigned>> marked;   // first row, rows
	std::vector<unsigned> compared;
	bool whole = false;
	unsigned marks = 0;

	bool holds(const void * constants, size_t bytes) {
		if (constants != block) return true;
		if (whole) memcpy(kept.data(), block, kept.size());
		for (const auto & [first, count] : marked) memcpy(&kept[16 * first], block + 16 * first, 16 * count);
		for (const unsigned row : compared) memcpy(&kept[16 * row], block + 16 * row, 16);
		whole = false;
		marked.clear();
		return memcmp(kept.data(), block, bytes) == 0;
	}
} s_keptBlock;
}  // namespace
extern "C" void jet2_gxm_constant_block(const void * block, unsigned bytes, const unsigned * compared, unsigned count) {
	s_keptBlock.block = (const uint8_t *)block;
	s_keptBlock.kept.assign(bytes, 0);
	s_keptBlock.compared.assign(compared, compared + count);
	s_keptBlock.whole = true;
}
extern "C" void jet2_gxm_constant_rows(unsigned first, unsigned count) {
	s_keptBlock.marked.emplace_back(first, count);
	s_keptBlock.marks++;
}

extern "C" void * HostDrawActionObject(void) { return nullptr; }
extern "C" int HostCurrentDrawAction(void ** vtable) { *vtable = nullptr; return 0; }

void AcquireSRWLockExclusive(SRWLOCK *) {}
void ReleaseSRWLockExclusive(SRWLOCK *) {}
void AcquireSRWLockShared(SRWLOCK *) {}
void ReleaseSRWLockShared(SRWLOCK *) {}
void * HostWatchAlloc(size_t) { return nullptr; }
bool HostWatchFree(void *) { return false; }

namespace jet2::device {
static void test_log(const char * line) { HostLog("%s", line); }
Tracker tracker(&test_log);
ab::Switch pixel_memo("JET2_M33_PIXELKEY");
ab::Switch prepare_fast("JET2_M33_PREPARE");
ab::Switch digest_memo("JET2_M33_PIXELDIGEST");
ab::Switch scalar_compare("JET2_M33_SCALAR");
ab::Switch texture_ahead("JET2_M33_TEXAHEAD");
ab::Switch kept_since("JET2_M33_ONEGEN");
ab::Switch fixed_memo("JET2_M33_FIXED");
bool timing, sampled, frame_dumps;
uint64_t heavy_us;
HandleGenerations handles;
const void * draw_caller;
uint32_t draw_number;
uint64_t now_us() { return 0; }
void log_line(const char * line) { test_log(line); }
}  // namespace jet2::device

namespace {

// A GPU that hands out numbers, in the order asked, so two builds that ask alike get the same ones.
class FakeGpu : public gpu::Device {
public:
	uintptr_t next = 0x1000;
	const char * Name() override { return "fake"; }
	gpu::Texture * CreateTexture(const gpu::TextureDesc &, const gpu::SubData *) override { return (gpu::Texture *)(next += 16); }
	void Release(gpu::Texture *) override {}
	void ClearColour(gpu::Texture *, const float *, const RECT *, UINT) override {}
	void ClearDepth(gpu::Texture *, bool, bool, float, uint8_t) override {}
	void Copy(gpu::Texture *, gpu::Texture *) override {}
	bool Read(gpu::Texture *, std::vector<uint8_t> &, UINT &, UINT &) override { return false; }
	gpu::Shader * CreateShader(gpu::Stage, const std::string &, uint16_t) override { return (gpu::Shader *)(next += 16); }
	bool ShaderCached(gpu::Stage, const std::string &) override { return true; }
	gpu::Geometry * CreateGeometry(const float *, UINT, UINT, const uint32_t *, UINT) override { return nullptr; }
	void Release(gpu::Geometry *) override {}
	void Submit(const gpu::Draw &) override {}
	UINT Samples(UINT) override { return 1; }
	void EndFrame(gpu::Texture *, UINT, UINT) override {}
	void Present() override {}
	void SetVSync(bool) override {}
	void Resize(UINT, UINT) override {}
};

std::mt19937 s_random;
unsigned Roll(unsigned below) { return s_random() % below; }
bool Once(unsigned in) { return Roll(in) == 0; }

// Values the states take in the game, and a few that no state has.
DWORD StateValue() {
	static const DWORD values[] = { 0, 1, 2, 3, 4, 5, 8, 0x100, 0x102, 0x200, 0x207, 0x300, 0x301, 0x302, 0x303,
	                                0x900, 0x901, 0x1B01, 0x1E01, 0x1E02, 0x8006, 0x800A, 0xFF00FF00u, 0x80808080u,
	                                0x3F800000u, 0x00010101u, 0x01010101u };
	return Once(8) ? (DWORD)s_random() : values[Roll(sizeof values / sizeof *values)];
}

struct Surface {
	XPixelContainer container;
};

XPixelContainer MakeSurface(UINT width, UINT height, DWORD format, size_t data) {
	XPixelContainer c{};
	EncodeTexture(&c, width, height, 1, 1, format, 0);
	c.Data = data;
	return c;
}

XPixelContainer s_colour[3], s_depth[2], s_plain[12];
VertexShaderObject * s_programs[6];
DWORD s_handles[8];
const uint16_t kAttributes[2] = { 0x0009, 0x020B };

void SetUp() {
	static FakeGpu gpu;
	g_gpu = &gpu;
	s_backWidth = 960;
	s_backHeight = 544;
	s_pictureWidth = 960;
	s_pictureHeight = 544;
	s_wideScale = 0.75f;
	g_options.drawDistance = 6000;
	g_options.anisotropy = 1;
	static XHostResource back;
	back.Data = 0x100000;
	EncodeTexture(&back, 640, 480, 1, 1, 0x12, 0);
	back.Data = 0x100000;
	s_backSurface = &back;
	s_colour[0] = back;
	s_colour[1] = MakeSurface(512, 512, 0x11, 0x200000);
	s_colour[2] = MakeSurface(256, 256, 0x06, 0x300000);   // swizzled: its scale is 1, as a plain texture's
	s_depth[0] = MakeSurface(640, 480, 0x2A, 0x400000);
	s_depth[1] = MakeSurface(512, 512, 0x2A, 0x500000);
	s_sceneTargets[0x200000] = true;
	s_sceneTargets[0x300000] = true;   // small beside the screen: its picture is blurred where it is sampled
	for (int i = 0; i < 12; i++) {
		// some name a target's memory: those are sampled as the target (when the sizes agree)
		s_plain[i] = i < 2    ? MakeSurface(512, 512, 0x11, 0x200000)
		             : i == 2 ? MakeSurface(640, 480, 0x12, 0x100000)
		             : i == 3 ? MakeSurface(256, 256, 0x06, 0x300000)
		                      : MakeSurface(64u << Roll(3), 64, Once(2) ? 0x0C : 0x06, 0x600000 + i * 0x1000);
	}
	jet2dev_bind_targets(&s_colour[0], &s_depth[0]);
	for (int i = 0; i < 6; i++) {
		VertexShaderObject * object = new VertexShaderObject;
		object->serial = 100 + i;
		object->id = 1000 + i;
		object->program.assign(4, 0);
		object->constantCount = i == 0 ? 192 : i == 1 ? 59 : 1 + Roll(192);
		object->shaders[0] = { kAttributes[0], (gpu::Shader *)(uintptr_t)(0x9000 + i * 32) };
		object->shaders[1] = { kAttributes[1], (gpu::Shader *)(uintptr_t)(0x9010 + i * 32) };
		object->shaderCount = 2;
		if (i == 2) object->constants.push_back({ 3, std::vector<float>(8, 2.5f) });
		s_programs[i] = object;
		s_handles[i] = NewHandle(object, 0) | 1;
	}
	s_handles[6] = 2;                      // XYZ
	s_handles[7] = 4 | 0x40 | 0x100;       // transformed, with a colour and a texture coordinate
	jet2dev_D3DDevice_SetVertexShader(s_handles[0]);
}

float SomeFloat() { return (float)(int)Roll(9) * 0.5f - 2.0f; }

void ChangeStateWords() {
	const int runs = 1 + (Once(6) ? Roll(6) : 0);
	for (int run = 0; run < runs; run++) {
		uint32_t first = Roll(274), count = 1 + Roll(Once(5) ? 40 : 3);
		if (Once(3)) first = 146 + Roll(4) * 32 + Roll(32);   // the stage states more often than their share
		if (first + count > 274) count = 274 - first;
		uint32_t values[64];
		for (uint32_t i = 0; i < count; i++) {
			values[i] = StateValue();
			const uint32_t word = first + i;
			if (word == RS_PSCOMBINERCOUNT) values[i] = Roll(10);
			if (word >= 146 && (word - 146) % 32 == TSS_COLOROP) values[i] = Roll(9);
		}
		jet2::calls::apply_state_words(first, values, count, D3D__RenderState, &D3D__TextureState[0][0]);
	}
}

void ChangeSomething() {
	switch (Roll(26)) {
	case 0: case 1: case 2: case 3: case 4: case 5: ChangeStateWords(); break;
	case 6: {
		XViewport v = s_viewport;
		if (Once(2)) v = { 0, 0, 640, 480, 0, 1 };
		else v = { (DWORD)Roll(3) * 16, (DWORD)Roll(3) * 16, 640u >> Roll(2), 480u >> Roll(2), Once(3) ? 0.25f : 0.0f, 1 };
		jet2dev_D3DDevice_SetViewport(&v);
		break;
	}
	case 7: jet2dev_bind_targets(&s_colour[Roll(3)], Once(4) ? nullptr : &s_depth[Roll(2)]); break;
	case 8: s_textures[Roll(4)] = Once(4) ? nullptr : &s_plain[Roll(12)]; break;
	case 9: {
		static DWORD definition[64];
		jet2dev_set_pixel_shader(Once(3) ? nullptr : definition);
		break;
	}
	case 10: {
		float constants[4 * 8];
		for (float & f : constants) f = SomeFloat();
		jet2dev_D3DDevice_SetVertexShaderConstant((INT)Roll(150) - 96 + 30, constants, 1 + Roll(8));
		break;
	}
	case 11: jet2dev_D3DDevice_SetShaderConstantMode(Once(3) ? 0x10 : Once(2) ? 1 : 0); break;
	case 12: jet2dev_D3DDevice_SetVertexShader(s_handles[Roll(8)]); break;
	case 13: jet2dev_D3DDevice_SetVertexData4f((INT)Roll(16), SomeFloat(), SomeFloat(), SomeFloat(), SomeFloat()); break;
	case 14: s_placeMove = Once(2) ? 0 : 3.5f * Roll(4); break;
	case 15: HostBackdrop(Roll(2)); break;
	case 16:
		if (Once(3)) g_hostHdr = !g_hostHdr;
		if (Once(3)) g_options.noFog = !g_options.noFog;
		if (Once(3)) g_options.anisotropy = Once(2) ? 1 : 4;
		if (Once(3)) s_wideScale = Once(2) ? 0.75f : 1.0f;
		break;
	case 17: {
		// a render target of the scene made and let go: the scene targets change
		XHostResource * made = nullptr;
		D3DDevice_CreateTexture(256, 256, 1, Once(2) ? 1 : 0, 0x12, 0, &made);
		if (Once(2)) s_colour[2] = *made;
		else D3DResource_Release(made);
		jet2dev_bind_targets(&s_colour[Roll(3)], &s_depth[Roll(2)]);
		break;
	}
	case 18: {
		XMatrix m{};
		for (int i = 0; i < 4; i++)
			for (int j = 0; j < 4; j++) m.m[i][j] = SomeFloat();
		if (Once(3)) m.m[0][2] = m.m[1][2] = m.m[0][3] = m.m[1][3] = m.m[3][3] = 0;
		jet2dev_D3DDevice_SetTransform(Roll(TS_MAX), &m);
		break;
	}
	case 19: s_textureMemo[Roll(1024)].frame = 0; break;   // a texture looked up again
	// the fixed pipeline's lights and material
	case 20: D3DDevice_LightEnable(Roll(4), Once(2)); break;
	case 21: case 22: {
		XLight light{};
		light.Type = (decltype(light.Type))(1 + Roll(3));
		for (int i = 0; i < 4; i++) light.Diffuse[i] = SomeFloat(), light.Ambient[i] = SomeFloat();
		light.Range = SomeFloat();
		if (Once(2)) D3DDevice_SetLight(Roll(4), &light);
		else D3DDevice_SetLight(Roll(4), &s_lights[Roll(4)]);   // as it was, or another light's
		break;
	}
	case 23: {
		XMaterial material{};
		for (int i = 0; i < 4; i++) material.Diffuse[i] = SomeFloat(), material.Emissive[i] = SomeFloat();
		material.Power = SomeFloat();
		D3DDevice_SetMaterial(Once(3) ? &s_material : &material);
		break;
	}
	// the fixed pipeline, lit, with the states its lights' words are made from
	case 24: case 25:
		jet2dev_D3DDevice_SetVertexShader(s_handles[6]);
		D3D__RenderState[RS_LIGHTING] = !Once(4);
		if (Once(3)) D3D__RenderState[RS_AMBIENT] = StateValue();
		if (Once(3)) D3D__RenderState[RS_DIFFUSEMATERIALSOURCE] = Roll(3);
		break;
	}
}

uint64_t Hash(const void * data, size_t bytes, uint64_t h) {
	const uint8_t * p = (const uint8_t *)data;
	for (size_t i = 0; i < bytes; i++) h = (h ^ p[i]) * 0x100000001B3ull;
	return h;
}

// The constants a generation named before: the same number must name the same bytes.
struct Named {
	uint32_t generation = 0;
	std::vector<uint8_t> bytes;
	bool holds(uint32_t now, const void * data, size_t size) {
		const bool same = now != generation || (bytes.size() == size && !memcmp(bytes.data(), data, size));
		generation = now;
		bytes.assign((const uint8_t *)data, (const uint8_t *)data + size);
		return same;
	}
};

}  // namespace

int main(int argc, char ** argv) {
	const unsigned seed = argc > 1 ? (unsigned)atoi(argv[1]) : 1;
	const int draws = argc > 2 ? atoi(argv[2]) : 200000;
	s_random.seed(seed);
	SetUp();
	// a third argument, "parts" or "full" (any with BASELINE): a line a draw of what the record holds, for comparing
	// two builds or two modes, instead of the check
	bool digests = argc > 3;
#ifdef BASELINE
	digests = true;
#else
	jet2::device::prepared_parts.mode = jet2::device::PrepareMode::kCheck;
	if (digests && !jet2::device::parse_prepare_mode(argv[3], jet2::device::prepared_parts.mode)) return 2;
#endif
	Named vertex, pixel, view, state, samplers[4];
	static DrawRecord r;
	unsigned failed = 0, prepared = 0;
	for (int i = 0; i < draws; i++) {
		if (Once(2)) ChangeSomething();
		if (Once(10)) ChangeSomething();
		const Place place = (Place)(Once(4) ? Roll(5) : PLACE_MIDDLE);
		const uint16_t attributes = kAttributes[Roll(2)];
		r.copyTo = r.copyFrom = nullptr;
		const DWORD fog = D3D__RenderState[RS_FOGENABLE];
		if (g_options.noFog) D3D__RenderState[RS_FOGENABLE] = 0;   // as DrawPlaced does
#ifdef BASELINE
		const bool ok = Prepare(attributes, place, r);
#else
		const bool ok = PrepareDraw(attributes, place, r);
#endif
		D3D__RenderState[RS_FOGENABLE] = fog;
		if (!ok) continue;
		prepared++;
		gpu::Draw & d = r.draw;
		if (!vertex.holds(d.vertexConstantsGeneration, d.vertexConstants, d.vertexConstantBytes) && failed++ < 8)
			printf("draw %d: a vertex constants generation names two contents\n", i);
		if (!pixel.holds(d.pixelConstantsGeneration, d.pixelConstants, d.pixelConstantBytes) && failed++ < 8)
			printf("draw %d: a pixel constants generation names two contents\n", i);
#ifndef BASELINE
		struct { float viewport[4]; RECT scissor; } seen;
		memcpy(seen.viewport, d.viewport, sizeof seen.viewport);
		seen.scissor = d.scissor;
		if (!view.holds(d.viewGeneration, &seen, sizeof seen) && failed++ < 8)
			printf("draw %d: a view generation names two contents\n", i);
		struct { gpu::State state; float blend[4]; uint32_t stencil; } fixed;
		memset(&fixed, 0, sizeof fixed);
		memcpy(&fixed.state, &d.state, sizeof d.state);
		fixed.state.topology = {};
		memcpy(fixed.blend, d.blendFactor, sizeof fixed.blend);
		fixed.stencil = d.stencilRef;
		if (!state.holds(d.stateGeneration, &fixed, sizeof fixed) && failed++ < 8)
			printf("draw %d: a state generation names two contents\n", i);
		for (int s = 0; s < 4; s++)
			if (d.textures[s] && !samplers[s].holds(d.samplerGeneration[s], &d.samplers[s], sizeof d.samplers[s]) &&
			    failed++ < 8)
				printf("draw %d: a sampler generation of stage %d names two contents\n", i, s);
		if (!s_keptBlock.holds(d.vertexConstants, d.vertexConstantBytes) && failed++ < 8)
			printf("draw %d: a row of the constant block was written without its mark\n", i);
#endif
		if (digests) {   // one line of everything the draw record and its constants hold
			uint64_t h = Hash(d.textures, sizeof d.textures, 0xCBF29CE484222325ull);
			for (int s = 0; s < 4; s++)
				if (d.textures[s]) h = Hash(&d.samplers[s], sizeof d.samplers[s], h);
			h = Hash(d.viewport, sizeof d.viewport, h);
			h = Hash(&d.scissor, sizeof d.scissor, h);
			h = Hash(&d.colour, sizeof d.colour, h);
			h = Hash(&d.depth, sizeof d.depth, h);
			h = Hash(&d.vertexShader, sizeof d.vertexShader, h);
			h = Hash(&d.pixelShader, sizeof d.pixelShader, h);
			d.state.topology = {};
			h = Hash(&d.state, sizeof d.state, h);
			h = Hash(d.blendFactor, sizeof d.blendFactor, h);
			h = Hash(&d.stencilRef, 1, h);
			h = Hash(&r.copyTo, sizeof r.copyTo, h);
			h = Hash(d.vertexConstants, d.vertexConstantBytes, h);
			h = Hash(d.pixelConstants, d.pixelConstantBytes, h);
			h = Hash(&d.vertexConstantsGeneration, 4, h);
			h = Hash(&d.pixelConstantsGeneration, 4, h);
			printf("%d %016llx\n", i, (unsigned long long)h);
		}
		d.state.topology = Once(2) ? gpu::Topology(1) : gpu::Topology(0);   // as DrawPlaced does after Prepare
	}
#ifndef BASELINE
	if (!s_keptBlock.block || !s_keptBlock.marks) {
		printf("the programs' constant block was not told, or no row of it was marked\n");
		failed++;
	}
	if (digests) return failed ? 1 : 0;
	const jet2::device::PreparedParts & parts = jet2::device::prepared_parts;
	const jet2::device::PrepareCensus & census = parts.census;
	printf("prepare parts test: seed %u: %u draws prepared, %u compared, %u differing; made again: pixel key %u, pixel "
	       "constants %u, samplers %u, fixed state %u, geometry %u, vertex data %u\n",
	       seed, prepared, parts.compared, parts.differing, census.made[0], census.made[1], census.made[2],
	       census.made[3], census.made[4], census.made[5]);
	if (parts.differing) failed++;
	// the test says nothing unless draws were in fact compared and parts in fact kept
	if (parts.compared < prepared || prepared < (unsigned)draws / 2) failed++;
	for (int i = 0; i < jet2::device::kCensusParts; i++)
		if (census.made[i] == 0 || (i != jet2::device::kCensusSamplers && census.made[i] > census.prepared * 4 / 5)) {
			printf("part %d was made %u times of %u draws: none, or almost every draw\n", i, census.made[i], census.prepared);
			failed++;
		}
#endif
	return failed ? 1 : 0;
}
