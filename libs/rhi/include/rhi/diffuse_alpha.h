#pragma once
// Spec M18-D4.15: draws whose alpha test passes for every fragment. A fixed-stage draw (no register combiners) starts
// each fragment's colour from its diffuse colour (stage_source.cpp: current = frag_diffuse), and its alpha test is the
// only way it discards. When the diffuse alpha is 1.0 at every vertex, the stages pass that alpha through, and the test
// passes on 1.0, no fragment is discarded: interpolating one value between vertices gives that value, and the GPU keeps
// COLOR0 as unsigned bytes (SDK graphics guide 5.5), so every fragment's alpha is 255. A renderer may then treat the
// draw as one without an alpha test. The stencil shadow volumes are such draws (frame 1300: 36 a title frame, 6 in the
// garage): blend ZERO/ONE ADD, no texture, SELECTARG1 DIFFUSE, alpha test GREATER 0, diffuse alpha 255.
//
// Two kinds of proof that the diffuse alpha is 1.0:
//   - from the draw's state, which any renderer can check when it draws: an NV2A program that never writes oD0.w (its
//     default is 1), and a lit fixed-function draw whose material alpha saturates to 1;
//   - from the vertex bytes, which the producer checks while they are in its cache (prove_diffuse_alpha): an unlit
//     fixed-function draw whose D3DCOLOR diffuse alpha is 255 at every vertex of its run.
// Plain C++ over DrawCall: the census and the PC tests run it.
#include <cstdint>

#include <rhi/draw_types.h>

namespace rhi {

// Whether no colour the draw's fragments compute reaches its target: nothing is written, or the blend is ZERO x source
// + ONE x destination with ADD, which leaves every written channel as it was (PipelineState blends colour and alpha
// alike).
bool colour_kept(const PipelineState& pipeline);

// Whether the stage chain's alpha is exactly 1.0 when the diffuse alpha is: each active stage (up to the first whose
// colour op is Disable, spec M3b §4.3) leaves CURRENT's alpha (alpha op Disable), selects DIFFUSE or CURRENT, or
// modulates two such arguments. False for register combiners and for any alpha that reads a texture.
bool stage_alpha_one_when_diffuse_one(const ProgramKey& key);

// Whether `func` with the reference `alpha_ref` (ALPHAREF / 255) passes alpha 1.0, for the two tests this rule takes:
// GREATER with a reference byte up to 254, and GREATER_EQUAL. The stage programs round the reference to a byte
// (alpha_test.glsl) or compare against the smallest alpha that passes (combiner_source.cpp native_cg_alpha_test); both
// pass 255 for these. False for any other function, Always included (no test: spec M18-D4.14 covers it), and for a
// reference outside [0, 1].
bool alpha_test_passes_one(CompareFunc func, float alpha_ref);

// Whether proving the draw's diffuse alpha from its vertex bytes could let a renderer drop its fragment work: its colour
// is kept, its stages pass the diffuse alpha through, and its alpha test passes on 1.0. A producer scans only such
// draws, which keeps the scan to the shadow volumes.
bool wants_diffuse_alpha_proof(const DrawCall& draw);

// Sets and returns draw.diffuse_alpha_one: true when wants_diffuse_alpha_proof(draw), the draw is unlit fixed function
// whose layout has a UByte4Norm diffuse (D3DCOLOR: bytes B, G, R, A), and every whole vertex of the run at `vertices`
// (draw.vertices.size bytes, draw.layout.stride apart) has alpha byte 255. A run the indices draw from lies inside it,
// so every vertex drawn is checked.
bool prove_diffuse_alpha(DrawCall& draw, const uint8_t* vertices);

// Whether the draw's diffuse alpha is 1.0 at every vertex: the producer's proof, an NV2A program that never writes
// oD0.w, or a lit fixed-function draw whose material alpha is at least 1 (fixed_vertex_cg.cpp:
// saturate(material_diffuse.a)).
bool diffuse_alpha_is_one(const DrawCall& draw);

// Whether every fragment of the draw passes its alpha test: its stages pass the diffuse alpha through, its test passes
// on 1.0, and its diffuse alpha is 1.0 at every vertex.
bool alpha_test_certified(const DrawCall& draw);

}  // namespace rhi
