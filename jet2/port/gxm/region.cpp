#include "region.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

#include "alpha.h"

namespace jet2::gxm {
namespace {

constexpr uint32_t kCells = AlphaGrid::kCells;

void lower(AlphaGrid& grid, uint32_t x, uint32_t y, uint32_t width, uint32_t height, uint8_t alpha) {
    uint8_t& cell = grid.smallest[y * kCells / height][x * kCells / width];
    cell = std::min(cell, alpha);
}

// floor(a / b) for b > 0: C++ rounds the quotient of a negative a towards zero.
int32_t floor_div(int32_t a, int32_t b) { return a >= 0 ? a / b : -((b - 1 - a) / b); }

// The cells of one axis, one bit each, where a sample can read texel `x` of a level of `size` texels. With the margin
// (fold_alpha_level) the sample's coordinate is in [(x - 1.5) / size, (x + 2.5) / size), and a cell is 1/16 wide. The
// last cell is taken whole even when the range ends at its start. Cells past an edge are those of the other side.
uint32_t cells_reading(uint32_t x, uint32_t size) {
    const int32_t cells = static_cast<int32_t>(kCells);
    const int32_t texel = static_cast<int32_t>(x), texels = static_cast<int32_t>(size);
    const int32_t first = floor_div((2 * texel - 3) * (cells / 2), texels);
    const int32_t last = floor_div((2 * texel + 5) * (cells / 2), texels);
    if (last - first + 1 >= cells) return (1u << kCells) - 1;
    uint32_t bits = 0;
    for (int32_t cell = first; cell <= last; ++cell)
        bits |= 1u << static_cast<uint32_t>((cell % cells + cells) % cells);
    return bits;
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
    for (uint32_t i = 0; i < count; ++i, uv += stride_floats) {
        const float u = uv[0], v = uv[1];
        // a NaN fails every comparison, so it must be looked for by itself
        finite &= std::fabs(u) <= 1e6f && std::fabs(v) <= 1e6f;
        box.u0 = std::min(box.u0, u);
        box.u1 = std::max(box.u1, u);
        box.v0 = std::min(box.v0, v);
        box.v1 = std::max(box.v1, v);
    }
    box.known = finite;
    return box;
}

uint8_t region_min_alpha(const AlphaGrid& grid, uint32_t width, uint32_t height, const CoordinateBox& box, bool wrap_u,
                         bool wrap_v) {
    if (!box.known) return 0;
    // the two texels of a bilinear sample at u are floor(u * size - 0.5) and the next
    const auto first = [](float low, uint32_t size) { return std::floor(low * static_cast<float>(size) - 0.5f) - 1; };
    const auto last = [](float high, uint32_t size) { return std::floor(high * static_cast<float>(size) - 0.5f) + 2; };
    const uint32_t columns = cells_of(first(box.u0, width), last(box.u1, width), width, wrap_u);
    const uint32_t rows = cells_of(first(box.v0, height), last(box.v1, height), height, wrap_v);
    uint8_t smallest = 255;
    for (uint32_t row = 0; row < kCells && smallest != 0; ++row) {   // nothing is smaller than 0
        if ((rows >> row & 1) == 0) continue;
        for (uint32_t column = 0; column < kCells; ++column)
            if (columns >> column & 1) smallest = std::min(smallest, grid.smallest[row][column]);
    }
    return smallest;
}

uint8_t remembered_min_alpha(RegionMemo& memo, const AlphaGrid& grid, uint32_t width, uint32_t height,
                             const CoordinateBox& box, uint32_t slot, float scale_u, float scale_v, bool wrap_u,
                             bool wrap_v) {
    uint32_t bits_u, bits_v;
    std::memcpy(&bits_u, &scale_u, sizeof bits_u);
    std::memcpy(&bits_v, &scale_v, sizeof bits_v);
    const uint8_t wrap = static_cast<uint8_t>((wrap_u ? 1 : 0) | (wrap_v ? 2 : 0));
    if (grid.serial != 0 && memo.grid == grid.serial && memo.slot == slot && memo.wrap == wrap &&
        memo.scale_u == bits_u && memo.scale_v == bits_v)
        return memo.smallest;
    const CoordinateBox scaled{box.u0 * scale_u, box.v0 * scale_v, box.u1 * scale_u, box.v1 * scale_v, box.known};
    memo = RegionMemo{grid.serial, bits_u, bits_v, static_cast<uint8_t>(slot), wrap,
                      region_min_alpha(grid, width, height, scaled, wrap_u, wrap_v)};
    return memo.smallest;
}

int coordinate_attribute(std::string_view vertex_hlsl, int set) {
    const std::string program_output = std::string("o.t0 = oT0;");
    if (vertex_hlsl.find(program_output) != std::string_view::npos) return program_source(vertex_hlsl, set);
    return fixed_function_source(vertex_hlsl, set);
}

}  // namespace jet2::gxm
