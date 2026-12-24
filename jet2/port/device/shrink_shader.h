// The programs of the boost's small picture (HostShrinkScene of host/device.cpp, edited by device_patches.py): the
// scene shrunk and blurred in one pass, and the constants of its draw.
//
// Jet2 shrinks the scene into a small picture and blurs that picture where the boost's ripple reads it, seventeen
// texture reads for each of the screen's 522240 pixels: 18 ms of the Vita's GPU in every frame of a boost. Here the
// same seventeen places are read while the small picture is made, for its 27840 pixels, and the ripple reads it once.
//
// The places and weights are Jet2's (the 2D fetch of host/shaders.cpp): the middle (4), eight places 1.5 texels of the
// small picture away (2 each) and eight 3 texels away, turned by half a step (1 each).
//
// The vertex program makes every coordinate, so the pixel program computes none: a read of an interpolant's .xy is
// issued before the pixel program runs (Graphics_Internals_Guide.md line 307), and ten interpolants have one. The
// other seven reads take a .zw, which costs a dependent read each. psp2shaderperf: 25 cycles a pixel, against 61 when
// the pixel program computed all seventeen.
//
// The scene is drawn in the rows the screen shows, an eighth to seven eighths of its square picture (game_patches.py),
// but the ripple reads up to a quarter of the picture beyond them near the screen's top and bottom. There is nothing
// to read there, so those rows are mirrored from inside. The mirror stands three texels inside the edge, for no read of
// the blur to leave the rows drawn. A vertex program cannot mirror a row between its vertices, so the draw is three
// bands of rows that meet at the two mirrors, each straight from its top to its bottom.
//
// tools/jet2shaders/extract.py reads the literals below for the shader bank, which finds a program by a hash of its
// text: a change here needs a new bank.
#pragma once

#include <stdint.h>

namespace jet2::device {

static const char kShrinkBlurVertex[] =
	"cbuffer K : register(b0) { float4 edges[4]; float4 tap[10]; };\n"
	"struct V2P { float4 pos : SV_Position; float4 c0 : TEXCOORD0; float4 c1 : TEXCOORD1; float4 c2 : TEXCOORD2;\n"
	"  float4 c3 : TEXCOORD3; float4 c4 : TEXCOORD4; float4 c5 : TEXCOORD5; float4 c6 : TEXCOORD6;\n"
	"  float2 c7 : TEXCOORD7; float2 c8 : TEXCOORD8; float2 c9 : TEXCOORD9; };\n"
	"V2P main(uint id : SV_VertexID) {\n"
	"  float4 r = edges[id >> 1];\n"
	"  float2 uv = float2(id & 1, r.y);\n"
	"  V2P o; o.pos = float4(uv.x * 2 - 1, r.x, 0, 1);\n"
	"  o.c0 = uv.xyxy + tap[0]; o.c1 = uv.xyxy + tap[1]; o.c2 = uv.xyxy + tap[2]; o.c3 = uv.xyxy + tap[3];\n"
	"  o.c4 = uv.xyxy + tap[4]; o.c5 = uv.xyxy + tap[5]; o.c6 = uv.xyxy + tap[6];\n"
	"  o.c7 = uv + tap[7].xy; o.c8 = uv + tap[8].xy; o.c9 = uv + tap[9].xy;\n"
	"  return o; }\n";

static const char kShrinkBlurPixel[] =
	"Texture2D t : register(t0); SamplerState s : register(s0);\n"
	"struct V2P { float4 pos : SV_Position; float4 c0 : TEXCOORD0; float4 c1 : TEXCOORD1; float4 c2 : TEXCOORD2;\n"
	"  float4 c3 : TEXCOORD3; float4 c4 : TEXCOORD4; float4 c5 : TEXCOORD5; float4 c6 : TEXCOORD6;\n"
	"  float2 c7 : TEXCOORD7; float2 c8 : TEXCOORD8; float2 c9 : TEXCOORD9; };\n"
	"float4 main(V2P i) : SV_Target {\n"
	"  float4 inner = t.Sample(s, i.c1.xy) + t.Sample(s, i.c2.xy) + t.Sample(s, i.c3.xy) + t.Sample(s, i.c4.xy)\n"
	"               + t.Sample(s, i.c5.xy) + t.Sample(s, i.c6.xy) + t.Sample(s, i.c7.xy) + t.Sample(s, i.c8.xy);\n"
	"  float4 outer = t.Sample(s, i.c9.xy) + t.Sample(s, i.c0.zw) + t.Sample(s, i.c1.zw) + t.Sample(s, i.c2.zw)\n"
	"               + t.Sample(s, i.c3.zw) + t.Sample(s, i.c4.zw) + t.Sample(s, i.c5.zw) + t.Sample(s, i.c6.zw);\n"
	"  return t.Sample(s, i.c0.xy) * (4.0 / 28) + inner * (2.0 / 28) + outer * (1.0 / 28); }\n";

// The vertex program's constants: the four edges of the three bands, and where each read is.
struct ShrinkConstants {
	float edges[4][4];   // an edge's place on the screen (clip y), the row of the scene's picture read there, 0, 0
	float tap[10][4];  // shares of the picture from the pixel's middle: .xy is read k, .zw read 10 + k
};

// The vertices of the three bands, two to an edge (vertex id 2 * edge + side).
static const uint32_t kShrinkIndices[18] = { 0, 1, 2, 2, 1, 3, 2, 3, 4, 4, 3, 5, 4, 5, 6, 6, 5, 7 };

// The constants for a small picture of width x height.
inline ShrinkConstants shrink_constants(float width, float height) {
	// in texels of the small picture: the middle, then each of the eight places 1.5 away beside its opposite, then
	// those 3 away
	static const float kAt[17][2] = {
		{ 0, 0 },
		{ 1.5f, 0 }, { -1.5f, 0 }, { 0, 1.5f }, { 0, -1.5f },
		{ 1.0607f, 1.0607f }, { -1.0607f, -1.0607f }, { 1.0607f, -1.0607f }, { -1.0607f, 1.0607f },
		{ 2.7716f, 1.1481f }, { -2.7716f, -1.1481f }, { -1.1481f, 2.7716f }, { 1.1481f, -2.7716f },
		{ 1.1481f, 2.7716f }, { -1.1481f, -2.7716f }, { -2.7716f, 1.1481f }, { 2.7716f, -1.1481f } };
	ShrinkConstants c = {};
	for (int k = 0; k < 17; k++) {
		float * tap = k < 10 ? &c.tap[k][0] : &c.tap[k - 10][2];
		tap[0] = kAt[k][0] / width;
		tap[1] = kAt[k][1] / height;
	}
	// the mirrors, three texels inside the rows drawn: a row beyond one reads as far inside it
	const float mirror = 0.5f - (0.375f - 3 / height);
	const float edge[4] = { 0, mirror, 1 - mirror, 1 };
	const float read[4] = { 2 * mirror, mirror, 1 - mirror, 1 - 2 * mirror };
	for (int i = 0; i < 4; i++) {
		c.edges[i][0] = 1 - 2 * edge[i];
		c.edges[i][1] = read[i];
	}
	return c;
}

}  // namespace jet2::device
