// The pixel shader of the boost's small picture (HostShrinkScene of host/device.cpp, edited by device_patches.py): the
// scene shrunk and blurred in one pass.
//
// Jet2 shrinks the scene into a small picture and blurs that picture where the boost's ripple reads it, seventeen
// texture reads for each of the screen's 522240 pixels: 18 ms of the Vita's GPU in every frame of a boost. Here the
// same seventeen places are read while the small picture is made, for its 27840 pixels, and the ripple reads it once.
//
// The places and weights are Jet2's (the 2D fetch of host/shaders.cpp): the middle (4), eight places 1.5 texels of the
// small picture away (2 each) and eight 3 texels away, turned by half a step (1 each). `texel` is that texel, as a
// share of the picture.
//
// The scene is drawn in the rows the screen shows, an eighth to seven eighths of its square picture (game_patches.py),
// but the ripple reads up to a quarter of the picture beyond them near the screen's top and bottom. There is nothing
// to read there, so those rows are mirrored from inside. The mirror stands three texels inside the edge, for no read of
// the blur to leave the rows drawn.
//
// tools/jet2shaders/extract.py reads the literal below for the shader bank, which finds a program by a hash of its
// text: a change here needs a new bank.
#pragma once

namespace jet2::device {

static const char kShrinkBlurPixel[] =
	"Texture2D t : register(t0); SamplerState s : register(s0); cbuffer K : register(b1) { float4 texel; };\n"
	"struct V2P { float4 pos : SV_Position; float2 uv : TEXCOORD0; };\n"
	"float4 Cross(float2 uv, float2 a, float2 b) {\n"
	"  return t.Sample(s, uv + a) + t.Sample(s, uv - a) + t.Sample(s, uv + b) + t.Sample(s, uv - b); }\n"
	"float4 main(V2P i) : SV_Target {\n"
	"  float2 uv = i.uv, e = texel.xy;\n"
	"  float y = uv.y - 0.5, fold = 0.375 - 3 * e.y;\n"
	"  uv.y = 0.5 + (y < 0 ? -1.0 : 1.0) * (fold - abs(fold - abs(y)));\n"
	"  float4 inner = Cross(uv, e * float2(1.5, 0), e * float2(0, 1.5))\n"
	"              + Cross(uv, e * float2(1.0607, 1.0607), e * float2(1.0607, -1.0607));\n"
	"  float4 outer = Cross(uv, e * float2(2.7716, 1.1481), e * float2(-1.1481, 2.7716))\n"
	"             + Cross(uv, e * float2(1.1481, 2.7716), e * float2(-2.7716, 1.1481));\n"
	"  return (4 * t.Sample(s, uv) + 2 * inner + outer) / 28; }\n";

}  // namespace jet2::device
