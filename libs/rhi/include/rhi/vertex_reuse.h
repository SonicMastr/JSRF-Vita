#pragma once
// The PS Vita GPU's vertex reuse (the SDK's "Basic Checkpoints for GPU Programming": each SGX core's VDM remembers the
// last 12 indices and skips shading a repeated one; sorted triangle lists usually beat strips). The frame census
// simulates it to count the vertices a frame shades, and the GXM backend orders the triangles of the draws it can for
// it. Plain C++ over 16-bit indices: the census runs on the PC.
#include <cstddef>
#include <cstdint>
#include <vector>

namespace rhi {

// The indices the reuse FIFO holds.
constexpr uint32_t kVertexReuseEntries = 12;

// The vertices the GPU shades for `indices` in order, with a FIFO of the last kVertexReuseEntries indices: an index in
// it is not shaded again, and a repeat does not move it (the oldest leaves first). The FIFO starts empty.
uint32_t shaded_vertices(const uint16_t* indices, size_t count);

// A triangle strip as a triangle list, as D3D and GXM draw it: triangle i is (s[i], s[i+1], s[i+2]), with the first two
// swapped when i is odd, so every triangle keeps its winding. A triangle that names an index twice covers no pixel and
// is left out (repeated indices join strips).
std::vector<uint16_t> strip_to_list(const uint16_t* strip, size_t count);

// Reorders the triangles of a triangle list (`count` indices, a multiple of 3; any remainder stays at the end) for the
// reuse FIFO: Tom Forsyth's linear-speed vertex cache optimization ("Linear-Speed Vertex Cache Optimisation", 2006),
// scored for a cache of kVertexReuseEntries. Each triangle keeps its own index order, so its winding; only the order
// of triangles changes. That changes what a draw shows only where order matters: blending, and two of its triangles
// covering a pixel at the same depth (the caller decides which draws may be reordered).
void optimize_for_reuse(uint16_t* indices, size_t count);

}  // namespace rhi
