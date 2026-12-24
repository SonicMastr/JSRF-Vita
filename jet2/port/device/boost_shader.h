// The boost's picture in one draw: the programs, in the HLSL subset Jet2's own shaders use (boost_picture.h has the
// constants, and what the draw stands for). One triangle covers the screen. The vertex program computes the three
// textures' coordinates, so the bump map and the scene's picture are read with interpolated coordinates in .xy (no
// dependent read); only the small picture's read waits for the bump map. tools/jet2shaders/extract.py reads the two
// literals below for the shader bank, which finds a program by a hash of its text: a change here needs a new bank.
#pragma once

namespace jet2::device {

static const char kBoostPictureVertex[] =
	"cbuffer K : register(b0) { float4 bump; float4 ghost; float4 scene; float4 depth; };\n"
	"struct V2P { float4 pos : SV_Position; float2 bump : TEXCOORD0; float2 ghost : TEXCOORD1; float2 scene : TEXCOORD2; };\n"
	"V2P main(uint id : SV_VertexID) {\n"
	"  float2 at = float2((id << 1) & 2, id & 2);\n"
	"  V2P o;\n"
	"  o.pos = float4(at * float2(2, -2) + float2(-1, 1), depth.x, 1);\n"
	"  o.bump = at * bump.xy + bump.zw;\n"
	"  o.ghost = at * ghost.xy + ghost.zw;\n"
	"  o.scene = at * scene.xy + scene.zw;\n"
	"  return o; }\n";

static const char kBoostPicturePixel[] =
	"Texture2D t0 : register(t0); SamplerState s0 : register(s0);\n"
	"Texture2D t1 : register(t1); SamplerState s1 : register(s1);\n"
	"Texture2D t2 : register(t2); SamplerState s2 : register(s2);\n"
	"cbuffer K : register(b1) { float4 bend; float4 mixing; };\n"
	"struct V2P { float4 pos : SV_Position; float2 bump : TEXCOORD0; float2 ghost : TEXCOORD1; float2 scene : TEXCOORD2; };\n"
	"half4 main(V2P i) : SV_Target {\n"
	"  half2 d = t0.Sample(s0, i.bump).bg * 2 - 1;\n"
	"  half3 ripple = t1.Sample(s1, i.ghost + float2(dot(bend.xy, d), dot(bend.zw, d))).rgb;\n"
	"  return half4(lerp(ripple, (half3)t2.Sample(s2, i.scene).rgb, (half)mixing.x), (half)mixing.y); }\n";

}   // namespace jet2::device
