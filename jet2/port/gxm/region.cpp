#include "region.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

#include "alpha.h"

namespace jet2::gxm {
namespace {

constexpr uint32_t kCells = AlphaGrid::kCells;

// A texel of alpha 255 lowers no cell, and most texels of a texture are that: they are left before the two divisions,
// which the Cortex-A9 does in software (a 512 by 512 texture has 262,144 texels, and a grid is built at every load).
void lower(AlphaGrid& grid, uint32_t x, uint32_t y, uint32_t width, uint32_t height, uint8_t alpha) {
    if (alpha == 255) return;
    uint8_t& cell = grid.smallest[y * kCells / height][x * kCells / width];
    cell = std::min(cell, alpha);
}

// floor(a / b) for b > 0: C++ rounds the quotient of a negative a towards zero.
int32_t floor_div(int32_t a, int32_t b) { return a >= 0 ? a / b : -((b - 1 - a) / b); }

// floor(x) for a small x, without a call into libm: the conversion truncates, which rounds a negative x up.
int32_t floor_of(float x) {
    const int32_t truncated = static_cast<int32_t>(x);
    return x < static_cast<float>(truncated) ? truncated - 1 : truncated;
}

// The cells `first` to `last` of one axis, one bit each. A cell past an edge is that of the other side.
uint32_t wrapped_cells(int32_t first, int32_t last) {
    constexpr uint32_t all = (1u << kCells) - 1;
    const int32_t count = last - first + 1;
    if (count >= static_cast<int32_t>(kCells)) return all;
    const uint32_t bits = (1u << count) - 1;
    const uint32_t at = static_cast<uint32_t>(first) % kCells;   // right for a negative first: 16 divides 2^32
    return (bits << at | bits >> (kCells - at)) & all;
}

// The cells of one axis, one bit each, where a sample can read texel `x` of a level of `size` texels. With the margin
// (fold_alpha_level) the sample's coordinate is in [(x - 1.5) / size, (x + 2.5) / size), and a cell is 1/16 wide. The
// last cell is taken whole even when the range ends at its start.
uint32_t cells_reading(uint32_t x, uint32_t size) {
    const int32_t cells = static_cast<int32_t>(kCells);
    const int32_t texel = static_cast<int32_t>(x), texels = static_cast<int32_t>(size);
    const int32_t first = floor_div((2 * texel - 3) * (cells / 2), texels);
    const int32_t last = floor_div((2 * texel + 5) * (cells / 2), texels);
    return wrapped_cells(first, last);
}

void lower_cells(AlphaGrid& grid, uint32_t rows, uint32_t columns, uint8_t alpha) {
    for (uint32_t row = 0; row < kCells; ++row) {
        if ((rows >> row & 1) == 0) continue;
        for (uint32_t column = 0; column < kCells; ++column)
            if (columns >> column & 1) grid.smallest[row][column] = std::min(grid.smallest[row][column], alpha);
    }
}

// The cells, one bit each, that hold the texels `first` to `last` of a row or column of `size` texels.
uint32_t cells_of(float first, float last, uint32_t size, bool wrap) {
    const float texels = static_cast<float>(size);
    constexpr uint32_t all = (1u << kCells) - 1;
    const auto span = [size](uint32_t from, uint32_t to) {
        const uint32_t a = from * kCells / size, b = to * kCells / size;
        return ((2u << b) - 1) & ~((1u << a) - 1);
    };
    if (!wrap) {
        const uint32_t from = static_cast<uint32_t>(std::max(0.0f, std::min(first, texels - 1)));
        const uint32_t to = static_cast<uint32_t>(std::max(0.0f, std::min(last, texels - 1)));
        return span(from, to);
    }
    if (last - first + 1 >= texels) return all;
    float shifted = std::fmod(first, texels);
    if (shifted < 0) shifted += texels;
    const uint32_t from = static_cast<uint32_t>(shifted);
    const uint32_t to = from + static_cast<uint32_t>(last - first);
    if (to < size) return span(from, to);
    return span(from, size - 1) | span(0, to - size);
}

// Adds to `set` every cell in one of the `rows` and one of the `columns`, one bit each. Only the rows given are walked:
// a small triangle reaches one or two, and it is walked for every triangle of a geometry.
void add_cells(CellSet& set, uint32_t rows, uint32_t columns) {
    for (uint32_t left = rows; left != 0; left &= left - 1) {   // left & (left - 1) drops the lowest set bit
        const uint32_t row = static_cast<uint32_t>(__builtin_ctz(left));
        set.rows[row] = static_cast<uint16_t>(set.rows[row] | columns);
    }
}

bool same_cells(const CellSet& a, const CellSet& b) { return std::memcmp(a.rows, b.rows, sizeof a.rows) == 0; }

// The smallest alpha of the cells of `set`; 255 for none.
uint8_t smallest_in(const AlphaGrid& grid, const CellSet& set) {
    uint8_t smallest = 255;
    for (uint32_t row = 0; row < kCells && smallest != 0; ++row) {   // nothing is smaller than 0
        if (set.rows[row] == 0) continue;
        for (uint32_t column = 0; column < kCells; ++column)
            if (set.rows[row] >> column & 1) smallest = std::min(smallest, grid.smallest[row][column]);
    }
    return smallest;
}

// The cells of the texels that the box proof takes for a sample inside `box`: the two of a bilinear sample and one more
// on each side.
CellSet box_proof_cells(uint32_t width, uint32_t height, const CoordinateBox& box, bool wrap_u, bool wrap_v) {
    // the two texels of a bilinear sample at u are floor(u * size - 0.5) and the next
    const auto first = [](float low, uint32_t size) { return std::floor(low * static_cast<float>(size) - 0.5f) - 1; };
    const auto last = [](float high, uint32_t size) { return std::floor(high * static_cast<float>(size) - 0.5f) + 2; };
    CellSet set;
    add_cells(set, cells_of(first(box.v0, height), last(box.v1, height), height, wrap_v),
              cells_of(first(box.u0, width), last(box.u1, width), width, wrap_u));
    return set;
}

// The triangles' cells (triangle_cells below) bound the texels that a sample of a triangle can read, as the box proof's
// do for the whole draw, but with a margin that does not depend on the texture:
// - Margin. A sample at coordinate u reads the two texels floor(u * size - 0.5) and the next, and the proof takes one
//   more on each side, so their texels start no further than 2.5 / size below u and 2.5 / size above. That is at most
//   2.5 / kCellsSmallestSide for a texture at least that large, so the cells of [low - margin, high + margin] hold every
//   level 0 texel of a sample inside [low, high]. The further levels are folded by the coordinate of the sample
//   (fold_alpha_level), so the cell of the coordinate itself, which is in the range, holds them.
// - Triangle. A sample of a triangle has a coordinate inside the triangle's box: it is a convex combination of the
//   three corners' coordinates (a sample is inside the triangle; the port draws without multisampling).
// - Wrap. A repeating axis samples the fraction of the coordinate, so a cell is taken modulo 16.
// - Clamp. A clamped axis reads the edge texels past an edge, which the other side's cells do not stand for: the cells
//   are used there only while every coordinate is inside [0, 1] (usable_cells), where the margin covers the edges.
constexpr float kCellsMargin = 2.5f * kCells / kCellsSmallestSide;   // in cells: 0.15625

// The farthest from the texture that coordinates may lie for cells to be built: near it a float keeps a coordinate to a
// small part of a texel.
constexpr float kCellsCoordinateLimit = 8;

// The cells of one axis, one bit each, for coordinates from `low` to `high`.
uint32_t coordinate_cells(float low, float high) {
    return wrapped_cells(floor_of(low * kCells - kCellsMargin), floor_of(high * kCells + kCellsMargin));
}

// Which float4 slots get cells: those that look like a texture coordinate, an attribute of two floats (z 0 and w 1),
// within the limit. This is a filter for cost and no part of the proof: the walk over the triangles is paid once a
// geometry on the device thread, and a position, a normal or a colour would pay it for nothing. A slot left out keeps
// the box's answer.
bool cells_built_for(const CoordinateBox& box) {
    return box.known && box.two_floats && box.u0 >= -kCellsCoordinateLimit && box.v0 >= -kCellsCoordinateLimit &&
           box.u1 <= kCellsCoordinateLimit && box.v1 <= kCellsCoordinateLimit;
}

// The lowest and the highest of three finite numbers, without the loop that std::min of a list makes.
float lowest(float a, float b, float c) {
    const float ab = a < b ? a : b;
    return ab < c ? ab : c;
}

float highest(float a, float b, float c) {
    const float ab = a > b ? a : b;
    return ab > c ? ab : c;
}

// The cells of one slot's coordinates `uv` (the first vertex's; `stride_floats` apart) for the indices as a list and as
// a strip, each triangle by its own box. Stops where the list's cells are `whole`: a strip has the list's triangles too,
// so neither can then say more than the box. Returns how many windows of three indices it looked at.
uint32_t slot_cells(const float* uv, uint32_t stride_floats, const uint32_t* indices, uint32_t index_count,
                    const CellSet& whole, CellSet& list, CellSet& strip) {
    uint32_t i = 0;
    for (; i + 2 < index_count; ++i) {
        const uint32_t a = indices[i], b = indices[i + 1], c = indices[i + 2];
        // a vertex twice: no area, so nothing is drawn (strips are joined by such triangles: SDK reference, Graphics
        // Internals Guide line 293)
        if (a == b || b == c || a == c) continue;
        const float* const p = uv + static_cast<size_t>(a) * stride_floats;
        const float* const q = uv + static_cast<size_t>(b) * stride_floats;
        const float* const r = uv + static_cast<size_t>(c) * stride_floats;
        const uint32_t rows = coordinate_cells(lowest(p[1], q[1], r[1]), highest(p[1], q[1], r[1]));
        const uint32_t columns = coordinate_cells(lowest(p[0], q[0], r[0]), highest(p[0], q[0], r[0]));
        add_cells(strip, rows, columns);
        if (i % 3 != 0) continue;   // a list's triangles are every third window of a strip's
        add_cells(list, rows, columns);
        if (same_cells(list, whole)) return i + 1;
    }
    return i;
}

// The triangles' cells of `slot` for a draw that makes `order` of the indices, or null where they do not hold: a texture
// smaller than their margin's, coordinates that are scaled (they are built for them as they are), or a clamped axis with
// coordinates past an edge.
const TriangleCells* usable_cells(const std::vector<TriangleCells>& cells, uint32_t width, uint32_t height,
                                  const CoordinateBox& box, uint32_t slot, float scale_u, float scale_v, bool wrap_u,
                                  bool wrap_v, CellOrder order) {
    if (width < kCellsSmallestSide || height < kCellsSmallestSide || scale_u != 1 || scale_v != 1) return nullptr;
    if (!wrap_u && !(box.u0 >= 0 && box.u1 <= 1)) return nullptr;
    if (!wrap_v && !(box.v0 >= 0 && box.v1 <= 1)) return nullptr;
    for (const TriangleCells& kept : cells)
        if (kept.slot == slot && kept.order == order) return &kept;
    return nullptr;
}

std::string_view trimmed(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

std::string_view next_line(std::string_view& rest) {
    const size_t end = rest.find('\n');
    const std::string_view line = rest.substr(0, end);
    rest.remove_prefix(end == std::string_view::npos ? rest.size() : end + 1);
    return trimmed(line);
}

bool starts(std::string_view s, std::string_view prefix) { return s.substr(0, prefix.size()) == prefix; }

// ATTRn of `vN` when the program declares it as its input, else -1.
int attribute_of(std::string_view hlsl, std::string_view name) {
    if (name.size() < 2 || name[0] != 'v') return -1;
    int n = 0;
    for (const char c : name.substr(1)) {
        if (c < '0' || c > '9') return -1;
        n = n * 10 + (c - '0');
    }
    const std::string declaration = "float4 " + std::string(name) + " = i.a" + std::to_string(n) + ";";
    return n < 16 && hlsl.find(declaration) != std::string_view::npos ? n : -1;
}

// The fixed function: `float4 t = vN; t.w = 1; o.tS = t;` as a block of its own.
int fixed_function_source(std::string_view hlsl, int set) {
    const std::string end = std::string("o.t") + static_cast<char>('0' + set) + " = t;";
    std::string_view rest = hlsl;
    std::string_view previous[2];
    while (!rest.empty()) {
        const std::string_view line = next_line(rest);
        if (line == end) {
            if (previous[1] != "t.w = 1;" || !starts(previous[0], "float4 t = ") || previous[0].back() != ';') return -1;
            return attribute_of(hlsl, previous[0].substr(11, previous[0].size() - 12));
        }
        previous[0] = previous[1];
        previous[1] = line;
    }
    return -1;
}

int component(char c) { return c == 'x' ? 0 : c == 'y' ? 1 : c == 'z' ? 2 : c == 'w' ? 3 : -1; }

// The operand `(vN.swz)` named by `letter` in `float4 A = (..), B = (..), C = (..);`.
std::string_view operand(std::string_view declaration, char letter) {
    const char head[] = {letter, ' ', '=', ' ', '(', 0};
    const size_t at = declaration.find(head);
    if (at == std::string_view::npos) return {};
    const size_t from = at + 5, close = declaration.find(')', from);
    return close == std::string_view::npos ? std::string_view() : declaration.substr(from, close - from);
}

// A vertex program (NV2A translation): exactly one statement writes oTn.x and .y, `oTn.<mask> = M|L.<swizzle>;` where M
// is A or L is C, A copy of an input's x and y; none writes w.
int program_source(std::string_view hlsl, int set) {
    const std::string target = std::string("oT") + static_cast<char>('0' + set) + ".";
    std::string_view rest = hlsl, declaration, m, l;
    int found = -1, writes = 0;
    while (!rest.empty()) {
        const std::string_view line = next_line(rest);
        if (starts(line, "float4 A = ")) declaration = line, m = l = {};
        if (starts(line, "float4 M = ") && line.back() == ';') m = line.substr(11, line.size() - 12);
        if (starts(line, "float4 L = ") && line.back() == ';') l = line.substr(11, line.size() - 12);
        if (!starts(line, target)) continue;
        const size_t equals = line.find(" = ");
        if (equals == std::string_view::npos) return -1;
        const std::string_view mask = line.substr(target.size(), equals - target.size());
        if (mask.find('w') != std::string_view::npos) return -1;
        if (mask.find('x') == std::string_view::npos && mask.find('y') == std::string_view::npos) continue;
        if (++writes > 1 || mask.substr(0, 2) != "xy") return -1;
        const std::string_view source = line.substr(equals + 3);   // `L.xy;`
        if (source.size() < 5 || source[1] != '.' || source.substr(2, 2) != "xy") return -1;
        const std::string_view value = source[0] == 'M' ? m : source[0] == 'L' ? l : std::string_view();
        if (value != "A" && value != "C") return -1;
        const std::string_view read = operand(declaration, value[0]);   // `v4.xyzw`
        const size_t dot = read.find('.');
        if (dot == std::string_view::npos || read.size() < dot + 3 || component(read[dot + 1]) != 0 ||
            component(read[dot + 2]) != 1)
            return -1;
        found = attribute_of(hlsl, read.substr(0, dot));
    }
    return found;
}

}  // namespace

bool build_alpha_grid(AlphaGrid& grid, gpu::Format format, const uint8_t* data, uint32_t width, uint32_t height,
                      uint32_t row_pitch) {
    if (width == 0 || height == 0) return false;
    std::memset(grid.smallest, 255, sizeof grid.smallest);
    if (format == gpu::FORMAT_BGRA8) {
        for (uint32_t y = 0; y < height; ++y)
            for (uint32_t x = 0; x < width; ++x)
                lower(grid, x, y, width, height, data[static_cast<size_t>(y) * row_pitch + 4 * x + 3]);
        return true;
    }
    uint8_t (*block_min)(const uint8_t*, uint32_t, uint32_t, uint32_t) =
        format == gpu::FORMAT_BC1 ? &min_alpha_bc1 : format == gpu::FORMAT_BC2 ? &min_alpha_bc2
        : format == gpu::FORMAT_BC3 ? &min_alpha_bc3 : nullptr;
    if (block_min == nullptr) return false;
    const uint32_t block_bytes = format == gpu::FORMAT_BC1 ? 8 : 16;
    for (uint32_t y = 0; y < height; y += 4) {
        const uint8_t* row = data + static_cast<size_t>(y / 4) * row_pitch;
        for (uint32_t x = 0; x < width; x += 4) {
            const uint8_t alpha = block_min(row + static_cast<size_t>(x / 4) * block_bytes, 4, 4, block_bytes);
            // every cell a texel of the block is in gets the block's smallest
            for (uint32_t i = 0; i < 16; ++i)
                if (x + i % 4 < width && y + i / 4 < height) lower(grid, x + i % 4, y + i / 4, width, height, alpha);
        }
    }
    return true;
}

bool fold_alpha_level(AlphaGrid& grid, gpu::Format format, const uint8_t* data, uint32_t width, uint32_t height,
                      uint32_t row_pitch) {
    if (width == 0 || height == 0) return false;
    const auto fold = [&grid, width, height](uint32_t x, uint32_t y, uint8_t alpha) {
        if (alpha != 255) lower_cells(grid, cells_reading(y, height), cells_reading(x, width), alpha);
    };
    if (format == gpu::FORMAT_BGRA8) {
        for (uint32_t y = 0; y < height; ++y)
            for (uint32_t x = 0; x < width; ++x) fold(x, y, data[static_cast<size_t>(y) * row_pitch + 4 * x + 3]);
        return true;
    }
    if (format != gpu::FORMAT_BC1 && format != gpu::FORMAT_BC2 && format != gpu::FORMAT_BC3) return false;
    const uint32_t block_bytes = format == gpu::FORMAT_BC1 ? 8 : 16;
    for (uint32_t y = 0; y < height; y += 4) {
        const uint8_t* row = data + static_cast<size_t>(y / 4) * row_pitch;
        for (uint32_t x = 0; x < width; x += 4) {
            const uint8_t* block = row + static_cast<size_t>(x / 4) * block_bytes;
            for (uint32_t i = 0; i < 16; ++i) {
                const uint32_t texel_x = x + i % 4, texel_y = y + i / 4;
                if (texel_x < width && texel_y < height) fold(texel_x, texel_y, block_texel_alpha(format, block, i));
            }
        }
    }
    return true;
}

CoordinateBox coordinate_box(const float* uv, uint32_t stride_floats, uint32_t count) {
    CoordinateBox box;
    if (count == 0) return box;
    box.u0 = box.u1 = uv[0];
    box.v0 = box.v1 = uv[1];
    bool finite = true;
    const bool float4s = stride_floats >= 4;
    bool two_floats = float4s;
    for (uint32_t i = 0; i < count; ++i, uv += stride_floats) {
        const float u = uv[0], v = uv[1];
        // a NaN fails every comparison, so it must be looked for by itself
        finite &= std::fabs(u) <= 1e6f && std::fabs(v) <= 1e6f;
        box.u0 = std::min(box.u0, u);
        box.u1 = std::max(box.u1, u);
        box.v0 = std::min(box.v0, v);
        box.v1 = std::max(box.v1, v);
        if (float4s) two_floats &= uv[2] == 0 && uv[3] == 1;
    }
    box.known = finite;
    box.two_floats = two_floats;
    return box;
}

uint8_t region_min_alpha(const AlphaGrid& grid, uint32_t width, uint32_t height, const CoordinateBox& box, bool wrap_u,
                         bool wrap_v) {
    if (!box.known) return 0;
    return smallest_in(grid, box_proof_cells(width, height, box, wrap_u, wrap_v));
}

std::vector<TriangleCells> triangle_cells(const float* vertices, uint32_t stride_floats, uint32_t slots,
                                          uint32_t vertex_count, const uint32_t* indices, uint32_t index_count,
                                          const CoordinateBox* boxes, uint32_t* walked) {
    std::vector<TriangleCells> found;
    if (walked != nullptr) std::fill_n(walked, slots, 0u);
    if (index_count < 3) return found;
    // an index that names no vertex: the geometry is never drawn (resources.cpp), and there is nothing to read
    for (uint32_t i = 0; i < index_count; ++i)
        if (indices[i] >= vertex_count) return found;
    for (uint32_t slot = 0; slot < slots; ++slot) {
        const CoordinateBox& box = boxes[slot];
        if (!cells_built_for(box)) continue;
        CellSet whole, list, strip;
        add_cells(whole, coordinate_cells(box.v0, box.v1), coordinate_cells(box.u0, box.u1));
        const uint32_t windows = slot_cells(vertices + 4 * slot, stride_floats, indices, index_count, whole, list, strip);
        if (walked != nullptr) walked[slot] = windows;
        if (same_cells(list, whole)) continue;
        found.push_back(TriangleCells{static_cast<uint8_t>(slot), CellOrder::kList, list});
        if (!same_cells(strip, whole))
            found.push_back(TriangleCells{static_cast<uint8_t>(slot), CellOrder::kStrip, strip});
    }
    found.shrink_to_fit();
    return found;
}

RegionBounds remembered_min_alpha(RegionMemo& memo, const AlphaGrid& grid, uint32_t width, uint32_t height,
                                  const CoordinateBox& box, uint32_t slot, float scale_u, float scale_v, bool wrap_u,
                                  bool wrap_v, const std::vector<TriangleCells>& cells, CellOrder order) {
    uint32_t bits_u, bits_v;
    std::memcpy(&bits_u, &scale_u, sizeof bits_u);
    std::memcpy(&bits_v, &scale_v, sizeof bits_v);
    const uint8_t wrap = static_cast<uint8_t>((wrap_u ? 1 : 0) | (wrap_v ? 2 : 0));
    if (grid.serial != 0 && memo.grid == grid.serial && memo.slot == slot && memo.wrap == wrap && memo.order == order &&
        memo.scale_u == bits_u && memo.scale_v == bits_v)
        return memo.smallest;
    RegionBounds bounds;
    if (box.known) {
        const CoordinateBox scaled{box.u0 * scale_u, box.v0 * scale_v, box.u1 * scale_u, box.v1 * scale_v, true};
        CellSet read = box_proof_cells(width, height, scaled, wrap_u, wrap_v);
        bounds.box = bounds.triangles = smallest_in(grid, read);
        const TriangleCells* const kept =
            usable_cells(cells, width, height, box, slot, scale_u, scale_v, wrap_u, wrap_v, order);
        if (kept != nullptr && bounds.box != 255) {
            // both sets hold the cell of every texel a sample reads, so what they share does too
            for (uint32_t row = 0; row < kCells; ++row)
                read.rows[row] = static_cast<uint16_t>(read.rows[row] & kept->cells.rows[row]);
            bounds.triangles = smallest_in(grid, read);
        }
    }
    memo = RegionMemo{grid.serial, bits_u, bits_v, static_cast<uint8_t>(slot), wrap, order, bounds};
    return bounds;
}

int coordinate_attribute(std::string_view vertex_hlsl, int set) {
    const std::string program_output = std::string("o.t0 = oT0;");
    if (vertex_hlsl.find(program_output) != std::string_view::npos) return program_source(vertex_hlsl, set);
    return fixed_function_source(vertex_hlsl, set);
}

}  // namespace jet2::gxm
