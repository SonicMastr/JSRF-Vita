// The PC half of the shader bank: the user's clone's host/shaders.cpp, compiled in place and linked with this, writes
// the HLSL the Vita build will hand to gpu::Device::CreateShader, one file a key. Nothing from the clone is copied into
// this repository; build.sh compiles the clone's file where it is.
//
//   jet2gen sample <pixel definitions>   print the sample keys (fixed function and pixel) on stdout
//   jet2gen hlsl <out dir> <key files>   write a file of HLSL for every key, and print "file stage mask" for each
//
// Key files (the format a running PC build of Jet2 will write, so it drops in here): one key a line,
//   <stage> <attribute mask, hex4> <words, hex8 each>
// stage vp: an NV2A vertex program's instruction words (4 an instruction, no header word);
// stage ff: the four words of FixedVertexSource's `fixed`;
// stage ps: the 48 words of MakePixelKey's key that are used (the rest are 0); the mask is 0.
// Empty lines and lines starting with # are skipped.
#include "xd3d.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

// What shaders.cpp reads from the rest of the host.
extern "C" {
DWORD D3D__RenderState[RS_MAX];
DWORD D3D__TextureState[4][32];
}
bool g_hostHdr;

namespace {

constexpr int kPixelWords = 48;      // the words of a pixel key that are used (device.cpp's PIXEL_KEY_USED)
constexpr int kDefinitionWords = 60; // a D3DPIXELSHADERDEF

[[noreturn]] void fail(const std::string & message) {
	fprintf(stderr, "jet2gen: %s\n", message.c_str());
	exit(2);
}

// ---- keys ------------------------------------------------------------------------------------------------------

std::string key_line(const char * stage, uint16_t mask, const uint32_t * words, size_t count) {
	char text[32];
	snprintf(text, sizeof text, "%s %04x", stage, mask);
	std::string line = text;
	for (size_t i = 0; i < count; i++) {
		snprintf(text, sizeof text, " %08x", words[i]);
		line += text;
	}
	return line;
}

class Keys {
public:
	void add(const std::string & line) {
		if (seen.insert(line).second) puts(line.c_str());
	}

private:
	std::set<std::string> seen;
};

// ---- fixed function vertex keys --------------------------------------------------------------------------------

// Attribute registers of the flexible vertex formats (device.cpp's LayoutFromFvf): position v0, normal v2, diffuse
// v3, specular v4, texture coordinates from v9.
uint16_t fixed_attributes(bool normal, bool diffuse, bool specular, int texcoords) {
	uint16_t mask = 1;
	if (normal) mask |= 1 << 2;
	if (diffuse) mask |= 1 << 3;
	if (specular) mask |= 1 << 4;
	for (int i = 0; i < texcoords; i++) mask |= 1 << (9 + i);
	return mask;
}

constexpr uint32_t kDefaultCoordinates = 0x03020100;   // stage n reads coordinate set n, no generation
// Direct3D 8's default material sources: diffuse from COLOR1 (1), specular from COLOR2 (2), ambient and emissive from
// the material (0), as two bits each in fixed[3].
constexpr uint32_t kDefaultSources = 1 | 2 << 4;

void add_fixed(Keys & keys, uint32_t flags, uint32_t coordinates, uint32_t transforms, uint32_t sources, uint16_t mask) {
	uint32_t fixed[4] = { flags, coordinates, transforms, sources };
	keys.add(key_line("ff", mask, fixed, 4));
}

void fixed_keys(Keys & keys) {
	// Transformed vertices: device.cpp sets only FIXED_TRANSFORMED, and the other three words are 0.
	for (int diffuse = 0; diffuse < 2; diffuse++)
		for (int specular = 0; specular < 2; specular++)
			for (int textures = 0; textures <= 2; textures++)
				add_fixed(keys, FIXED_TRANSFORMED, 0, 0, 0, fixed_attributes(false, diffuse, specular, textures));
	// Untransformed, not lit: fog, colour vertex and the vertex's inputs; COLORVERTEX is D3D's default.
	for (int colour = 0; colour < 2; colour++)
		for (int fog = 0; fog < 2; fog++)
			for (int normal = 0; normal < 2; normal++)
				for (int diffuse = 0; diffuse < 2; diffuse++)
					for (int textures = 0; textures <= 2; textures++) {
						uint32_t flags = (colour ? FIXED_COLORVERTEX : 0) | (fog ? FIXED_FOG : 0);
						add_fixed(keys, flags, kDefaultCoordinates, 0, 0, fixed_attributes(normal, diffuse, false, textures));
					}
	// Lit: 0 to 3 lights, mostly directional (the game's stage light).
	const uint32_t light_types[4] = { 0, 3 << 8, (3 | 1 << 2) << 8, (3 | 1 << 2 | 2 << 4) << 8 };
	for (int lights = 0; lights <= 3; lights++)
		for (int specular = 0; specular < 2; specular++)
			for (int colour = 0; colour < 2; colour++)
				for (int normalize = 0; normalize < 2; normalize++)
					for (int fog = 0; fog < 2; fog++)
						for (int textures = 0; textures <= 2; textures++) {
							uint32_t flags = FIXED_LIGHTING | (specular ? FIXED_SPECULAR : 0) |
							                 (colour ? FIXED_COLORVERTEX : 0) | (normalize ? FIXED_NORMALIZE : 0) |
							                 (fog ? FIXED_FOG : 0) | lights << 8;
							add_fixed(keys, flags, kDefaultCoordinates, 0, kDefaultSources | light_types[lights],
							          fixed_attributes(true, colour, false, textures));
						}
	// The rarer switches, so their code is compiled at least once: range fog, the local viewer, the material sources
	// that read a vertex colour, texture coordinate generation, texture transforms (2 and 3 values, projected).
	const uint16_t full = fixed_attributes(true, true, true, 4);
	for (int range = 0; range < 2; range++)
		for (int viewer = 0; viewer < 2; viewer++) {
			uint32_t flags = FIXED_LIGHTING | FIXED_SPECULAR | FIXED_NORMALIZE | FIXED_COLORVERTEX | FIXED_FOG |
			                 (range ? FIXED_RANGEFOG : 0) | (viewer ? FIXED_LOCALVIEWER : 0) | 3 << 8;
			add_fixed(keys, flags, kDefaultCoordinates, 0, (1 | 1 << 2 | 2 << 4 | 2 << 6) | (1 | 2 << 2 | 3 << 4) << 8, full);
		}
	for (uint32_t generate = 1; generate <= 3; generate++)
		add_fixed(keys, FIXED_NORMALIZE | FIXED_COLORVERTEX, kDefaultCoordinates | generate << 4, 0, 0, full);
	for (uint32_t count : { 2u, 3u, 4u })
		for (uint32_t projected : { 0u, 0x80u }) {
			uint32_t transform = count | projected;
			add_fixed(keys, FIXED_COLORVERTEX, kDefaultCoordinates, transform | transform << 8, 0, full);
			add_fixed(keys, FIXED_COLORVERTEX, kDefaultCoordinates | 2u << 4, transform, 0, full);
		}
	// Eight lights, the most.
	add_fixed(keys, FIXED_LIGHTING | FIXED_SPECULAR | 8 << 8, kDefaultCoordinates, 0, 0xFFFFu << 8 | kDefaultSources,
	          fixed_attributes(true, false, false, 1));
}

// ---- pixel keys ------------------------------------------------------------------------------------------------

void clear_state() {
	memset(D3D__RenderState, 0, sizeof D3D__RenderState);
	memset(D3D__TextureState, 0, sizeof D3D__TextureState);
}

struct PixelSettings {
	int fog = 0;          // 0 off, else the key's fog mode 1 to 4
	int alpha = 0;        // 0 off, else the compare function 1 to 8
	bool specular = false;
};

void apply(const PixelSettings & settings) {
	DWORD * rs = D3D__RenderState;
	if (settings.fog) {
		rs[RS_FOGENABLE] = 1;
		rs[RS_FOGTABLEMODE] = settings.fog - 1;
	}
	if (settings.alpha) {
		rs[RS_ALPHATESTENABLE] = 1;
		rs[RS_ALPHAFUNC] = 0x200 + settings.alpha - 1;   // D3DCMPFUNC, numbered as GL's
	}
	rs[RS_SPECULARENABLE] = settings.specular;
}

void add_pixel(Keys & keys, bool combiners, const int (&dimensions)[4]) {
	uint32_t key[PIXEL_KEY_SIZE];
	MakePixelKey(key, combiners, dimensions);
	keys.add(key_line("ps", 0, key, kPixelWords));
}

// The dimension of the texture each stage of a definition's texture modes reads: 0 for no texture.
void dimensions_of(uint32_t modes, int (&dimensions)[4]) {
	for (int stage = 0; stage < 4; stage++) {
		uint32_t mode = (modes >> (5 * stage)) & 31;
		bool samples = mode != 0 && mode != 4 && mode != 5 && mode != 0x11;
		dimensions[stage] = !samples ? 0 : mode == 3 ? 6 : mode == 2 ? 3 : 2;
	}
}

// SetPixelShader copies the definition's words into the render states of the same numbers, except the last three.
void apply_definition(const std::vector<uint32_t> & definition) {
	memcpy(D3D__RenderState, definition.data(), 57 * sizeof(DWORD));
	D3D__RenderState[RS_PSTEXTUREMODES] = definition[54];
	D3D__RenderState[RS_PSDOTMAPPING] = definition[55];
	D3D__RenderState[RS_PSINPUTTEXTURE] = definition[56];
}

void combiner_keys(Keys & keys, const std::vector<std::vector<uint32_t>> & definitions) {
	for (const auto & definition : definitions)
		for (int fog : { 0, 1, 4 })
			for (int alpha : { 0, 5 })
				for (int specular = 0; specular < 2; specular++) {
					clear_state();
					apply_definition(definition);
					apply({ fog, alpha, specular != 0 });
					int dimensions[4];
					dimensions_of(definition[54], dimensions);
					add_pixel(keys, true, dimensions);
				}
	if (definitions.empty()) return;
	const auto & first = definitions[0];
	// every alpha function and fog mode once, no texture bound, alpha kill, and the other texture modes
	for (int alpha = 1; alpha <= 8; alpha++) {
		clear_state();
		apply_definition(first);
		apply({ 1 + alpha % 4, alpha, false });
		int dimensions[4];
		dimensions_of(first[54], dimensions);
		add_pixel(keys, true, dimensions);
	}
	for (const auto & definition : definitions) {
		clear_state();
		apply_definition(definition);
		int none[4] = { 0, 0, 0, 0 };
		add_pixel(keys, true, none);
		clear_state();
		apply_definition(definition);
		int dimensions[4];
		dimensions_of(definition[54], dimensions);
		for (int stage = 0; stage < 4; stage++)
			if (dimensions[stage]) D3D__TextureState[stage][TSS_ALPHAKILL] = 1;
		add_pixel(keys, true, dimensions);
	}
	for (uint32_t mode : { 1u, 2u, 3u, 4u, 5u, 6u, 7u, 0x0Fu, 0x10u, 0x11u }) {
		clear_state();
		apply_definition(first);
		uint32_t modes = 1 | mode << 5 | mode << 10 | 1 << 15;
		if (mode == 4 || mode == 5) modes = 1 | mode << 5 | 1 << 10 | mode << 15;
		D3D__RenderState[RS_PSTEXTUREMODES] = modes;
		D3D__RenderState[RS_PSINPUTTEXTURE] = 0x00100000;   // stage 2 reads stage 0, stage 3 reads stage 1
		int dimensions[4];
		dimensions_of(modes, dimensions);
		add_pixel(keys, true, dimensions);
	}
}

struct Stage {
	uint32_t colour, colour1, colour2, alpha, alpha1, alpha2;
	uint32_t colour0 = 0, alpha0 = 0, result = 1;
};

// D3DTA argument sources (Xbox numbering, as shaders.cpp's StageArgument reads them).
constexpr uint32_t kDiffuse = 0, kCurrent = 1, kTexture = 2, kFactor = 3, kSpecular = 4, kTemporary = 5;
constexpr uint32_t kComplement = 0x10, kAlphaReplicate = 0x20;

void add_stages(Keys & keys, const std::vector<Stage> & stages, const int (&dimensions)[4], PixelSettings settings,
                int alpha_kill_stage = -1, int projected_stage = -1) {
	clear_state();
	apply(settings);
	for (size_t i = 0; i < stages.size(); i++) {
		DWORD * t = D3D__TextureState[i];
		const Stage & s = stages[i];
		t[TSS_COLOROP] = s.colour;
		t[TSS_COLORARG0] = s.colour0;
		t[TSS_COLORARG1] = s.colour1;
		t[TSS_COLORARG2] = s.colour2;
		t[TSS_ALPHAOP] = s.alpha;
		t[TSS_ALPHAARG0] = s.alpha0;
		t[TSS_ALPHAARG1] = s.alpha1;
		t[TSS_ALPHAARG2] = s.alpha2;
		t[TSS_RESULTARG] = s.result;
	}
	if (alpha_kill_stage >= 0) D3D__TextureState[alpha_kill_stage][TSS_ALPHAKILL] = 1;
	if (projected_stage >= 0) D3D__TextureState[projected_stage][TSS_TEXTURETRANSFORMFLAGS] = 0x103;
	add_pixel(keys, false, dimensions);
}

void stage_keys(Keys & keys) {
	const Stage modulate = { 4, kTexture, kDiffuse, 4, kTexture, kDiffuse };
	const Stage select_texture = { 2, kTexture, kDiffuse, 2, kTexture, kDiffuse };
	const Stage select_diffuse = { 3, kTexture, kDiffuse, 3, kTexture, kDiffuse };
	const Stage add = { 7, kTexture, kDiffuse, 4, kTexture, kDiffuse };
	const Stage modulate2x = { 5, kTexture, kDiffuse, 2, kTexture, kDiffuse };
	const Stage blend_texture = { 14, kTexture, kDiffuse, 2, kDiffuse, kDiffuse };
	const Stage by_factor = { 4, kTexture, kFactor, 4, kTexture, kFactor };
	const Stage next_add = { 7, kTexture, kCurrent, 3, kTexture, kCurrent };
	const Stage next_modulate = { 4, kTexture, kCurrent, 4, kTexture, kCurrent };
	const Stage next_blend = { 13, kTexture, kCurrent, 3, kTexture, kCurrent };
	const std::vector<std::vector<Stage>> setups = {
		{ modulate },          { select_texture },      { add },
		{ modulate2x },        { blend_texture },       { by_factor },
		{ modulate, next_add }, { modulate, next_modulate }, { select_texture, next_blend },
	};
	for (const auto & setup : setups)
		for (int fog : { 0, 1 })
			for (int alpha : { 0, 5 })
				for (int specular = 0; specular < 2; specular++) {
					int dimensions[4] = { 2, setup.size() > 1 ? 2 : 0, 0, 0 };
					add_stages(keys, setup, dimensions, { fog, alpha, specular != 0 });
				}
	// no texture bound: the diffuse selected, with fog and alpha test
	for (int fog : { 0, 1 })
		for (int alpha : { 0, 5 }) {
			int none[4] = { 0, 0, 0, 0 };
			add_stages(keys, { select_diffuse }, none, { fog, alpha, false });
			add_stages(keys, { modulate }, none, { fog, alpha, false });
		}
	int one[4] = { 2, 0, 0, 0 }, two[4] = { 2, 2, 0, 0 }, cube[4] = { 2, 6, 0, 0 }, volume[4] = { 3, 0, 0, 0 };
	int opaque[4] = { 2 | PIXEL_OPAQUE, 0, 0, 0 };
	for (int fog = 2; fog <= 4; fog++) add_stages(keys, { modulate }, one, { fog, 0, false });
	for (int alpha = 1; alpha <= 8; alpha++) add_stages(keys, { modulate }, one, { 0, alpha, false });
	add_stages(keys, { modulate }, one, {}, 0);
	add_stages(keys, { modulate }, one, { 1, 5, true }, 0, 0);
	add_stages(keys, { modulate, next_modulate }, two, {}, -1, 1);
	add_stages(keys, { modulate, next_add }, cube, {});
	add_stages(keys, { modulate }, volume, {});
	add_stages(keys, { modulate }, opaque, {});
	add_stages(keys, { modulate, next_modulate }, one, {});   // the second stage's texture is missing
	Stage temporary = modulate;
	temporary.result = kTemporary;
	add_stages(keys, { temporary, { 7, kTemporary, kCurrent, 2, kTemporary, kCurrent } }, two, {});
	add_stages(keys, { { 4, kTexture | kAlphaReplicate, kDiffuse | kComplement, 4, kTexture | kComplement, kSpecular } },
	           one, { 0, 0, true });
	// every operation once
	for (uint32_t op = 2; op <= 24; op++) {
		Stage s = { op, kTexture, kCurrent, op, kTexture, kDiffuse };
		s.colour0 = kDiffuse;
		s.alpha0 = kFactor;
		add_stages(keys, { select_texture, s }, two, {});
	}
}

std::vector<std::vector<uint32_t>> read_definitions(const char * path) {
	std::ifstream in(path);
	if (!in) fail(std::string("cannot read ") + path);
	std::vector<std::vector<uint32_t>> definitions;
	std::string line;
	while (std::getline(in, line)) {
		std::istringstream words(line);
		std::vector<uint32_t> definition;
		std::string word;
		while (words >> word) definition.push_back((uint32_t)strtoul(word.c_str(), nullptr, 16));
		if (definition.empty()) continue;
		if (definition.size() != kDefinitionWords) fail("a pixel definition is 60 words");
		definitions.push_back(definition);
	}
	return definitions;
}

// ---- HLSL ------------------------------------------------------------------------------------------------------

uint64_t fnv1a64(const std::string & data) {
	uint64_t hash = 0xCBF29CE484222325ull;
	for (unsigned char byte : data) hash = (hash ^ byte) * 0x100000001B3ull;
	return hash;
}

std::string source_of(const std::string & stage, uint16_t mask, std::vector<uint32_t> & words) {
	if (stage == "vp") {
		if (words.empty() || words.size() % 4) fail("a vertex program key is whole instructions");
		return ProgramVertexSource((const DWORD *)words.data(), (UINT)words.size() / 4, mask);
	}
	if (stage == "ff") {
		if (words.size() != 4) fail("a fixed function key is 4 words");
		return FixedVertexSource(words.data(), mask);
	}
	if (stage == "ps") {
		if (words.size() != kPixelWords) fail("a pixel key is 48 words");
		words.resize(PIXEL_KEY_SIZE, 0);
		return PixelSource(words.data(), PIXEL_KEY_SIZE);
	}
	fail("unknown stage " + stage);
}

void write_hlsl(const std::string & folder, const std::vector<std::string> & key_files) {
	std::set<std::string> written;
	for (const std::string & path : key_files) {
		std::ifstream in(path);
		if (!in) fail("cannot read " + path);
		std::string line;
		int number = 0;
		while (std::getline(in, line)) {
			number++;
			std::istringstream fields(line);
			std::string stage, mask_text, word;
			if (!(fields >> stage) || stage[0] == '#') continue;
			if (!(fields >> mask_text)) fail(path + ": line " + std::to_string(number) + " has no mask");
			uint16_t mask = (uint16_t)strtoul(mask_text.c_str(), nullptr, 16);
			std::vector<uint32_t> words;
			while (fields >> word) words.push_back((uint32_t)strtoul(word.c_str(), nullptr, 16));
			std::string source = source_of(stage, mask, words);
			char name[64];
			snprintf(name, sizeof name, "%s_%016llx.hlsl", stage.c_str(), (unsigned long long)fnv1a64(source));
			if (!written.insert(name).second) continue;
			std::ofstream out(folder + "/" + name, std::ios::binary);
			out << source;
			if (!out) fail("cannot write " + folder + "/" + name);
			printf("%s %s %04x\n", name, stage.c_str(), stage == "ps" ? 0 : mask);
		}
	}
}

}  // namespace

int main(int argc, char ** argv) {
	// shaders.cpp reads it (a debugging view of one input); it must be unset for the sources to be the game's.
	unsetenv("JSRF_VIEW");
	if (argc == 3 && !strcmp(argv[1], "sample")) {
		Keys keys;
		std::vector<std::vector<uint32_t>> definitions = read_definitions(argv[2]);
		fixed_keys(keys);
		combiner_keys(keys, definitions);
		stage_keys(keys);
		return 0;
	}
	if (argc >= 4 && !strcmp(argv[1], "hlsl")) {
		write_hlsl(argv[2], std::vector<std::string>(argv + 3, argv + argc));
		return 0;
	}
	fail("usage: jet2gen sample <pixel definitions> | jet2gen hlsl <out dir> <key files>");
}
