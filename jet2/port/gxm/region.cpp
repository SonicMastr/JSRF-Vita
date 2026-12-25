#include "region.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

#include "alpha.h"
#include "alpha_rows.h"

namespace jet2::gxm {
namespace {

constexpr uint32_t kCells = AlphaGrid::kCells;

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

// n of ATTRn when the program declares the register `name`, `vN`, as that input of its vertices, else -1.
int8_t attribute_of(const SourceLines& source, std::string_view name) {
    const std::string_view value = source.input(name);   // `i.aN`, or `defaults[N]`
    if (!starts(value, "i.a") || value.substr(3) != name.substr(1)) return -1;
    int n = 0;
    for (const char c : value.substr(3)) {
        if (c < '0' || c > '9' || n > 1) return -1;   // of two digits the first is a 1
        n = n * 10 + (c - '0');
    }
    return n < 16 ? static_cast<int8_t>(n) : -1;
}

using Coordinates = std::array<int8_t, 4>;
constexpr Coordinates kNoCoordinates = {-1, -1, -1, -1};

// The set of a name ending "t0" to "t3", else -1.
int set_of(char digit) { return digit >= '0' && digit <= '3' ? digit - '0' : -1; }

// The fixed function: `float4 t = vN; t.w = 1; o.tS = t;` as a block of its own, the first for each set.
Coordinates fixed_function_source(const SourceLines& source) {
    Coordinates found = kNoCoordinates;
    unsigned seen = 0;   // bit S: an `o.tS = t;` was there
    for (size_t i = 2; i < source.size(); ++i) {
        const std::string_view line = source[i];
        const int set = line.size() == 9 && starts(line, "o.t") && is(line.substr(4), " = t;") ? set_of(line[3]) : -1;
        if (set < 0 || (seen >> set & 1)) continue;
        seen |= 1u << set;
        const std::string_view from = source[i - 2];
        if (is(source[i - 1], "t.w = 1;") && starts(from, "float4 t = ") && from.back() == ';')
            found[set] = attribute_of(source, from.substr(11, from.size() - 12));
    }
    return found;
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

// What a vertex program (NV2A translation) writes into one coordinate set.
struct SetWrites {
    std::string_view from;   // the input that the one write of x and y copies, `v4`
    int writes = 0;          // of x or y
    bool other = false;      // some write is of another form
};

// `oTn.<mask> = M|L.<swizzle>;`, what follows the point; `declaration`, `m` and `l` are those of its instruction.
void read_write(std::string_view write, std::string_view declaration, std::string_view m, std::string_view l,
                SetWrites& set) {
    set.other = true;
    const size_t equals = write.find(" = ");
    if (equals == std::string_view::npos) return;
    const std::string_view mask = write.substr(0, equals);
    if (mask.find('w') != std::string_view::npos) return;
    if (mask.find('x') == std::string_view::npos && mask.find('y') == std::string_view::npos) {
        set.other = false;
        return;
    }
    if (++set.writes > 1 || mask.substr(0, 2) != "xy") return;
    const std::string_view source = write.substr(equals + 3);   // `L.xy;`
    if (source.size() < 5 || source[1] != '.' || source.substr(2, 2) != "xy") return;
    const std::string_view value = source[0] == 'M' ? m : source[0] == 'L' ? l : std::string_view();
    if (value != "A" && value != "C") return;
    const std::string_view read = operand(declaration, value[0]);   // `v4.xyzw`
    const size_t dot = read.find('.');
    if (dot == std::string_view::npos || read.size() < dot + 3 || component(read[dot + 1]) != 0 ||
        component(read[dot + 2]) != 1)
        return;
    set.from = read.substr(0, dot);
    set.other = false;
}

// A vertex program: exactly one statement writes oTn.x and .y, `oTn.<mask> = M|L.<swizzle>;` where M is A or L is C, A
// copy of an input's x and y; none writes w.
Coordinates program_source(const SourceLines& source) {
    SetWrites sets[4];
    std::string_view declaration, m, l;
    for (const std::string_view line : source) {
        if (starts(line, "float4 ") && line.back() == ';') {
            if (starts(line, "float4 M = ")) m = line.substr(11, line.size() - 12);
            else if (starts(line, "float4 L = ")) l = line.substr(11, line.size() - 12);
        }
        if (starts(line, "float4 A = ")) declaration = line, m = l = {};
        if (!starts(line, "oT") || line.size() < 4 || line[3] != '.') continue;
        const int set = set_of(line[2]);
        if (set >= 0 && !sets[set].other) read_write(line.substr(4), declaration, m, l, sets[set]);
    }
    Coordinates found = kNoCoordinates;
    for (int set = 0; set < 4; ++set)
        if (!sets[set].other) found[set] = attribute_of(source, sets[set].from);
    return found;
}

// ---- the grid's build -----------------------------------------------------------------------------------------
//
// A level lowers each cell to the smallest alpha of the texels that the cell's samples can read: the columns of its
// texels and their rows, each a set of cells by itself (cells_reading, or the cell of the texel for the first level).
// So the level is walked as runs of texels along each axis that share their cells: the texels of a run of rows are
// lowered into one row of column minima, and each run of columns of that row lowers its cells, without a division or a
// cell for any texel. A texel of alpha 255 lowers nothing, and a run of them is left.

// The texels from the previous run's end to `end`, which the same cells hold (bit n: cell n).
struct Run {
    uint32_t end;
    uint32_t cells;
};

void add_run(std::vector<Run>& runs, uint32_t x, uint32_t cells) {
    if (!runs.empty() && runs.back().cells == cells) runs.back().end = x + 1;
    else runs.push_back(Run{x + 1, cells});
}

// The runs of the first level's texels: texel x is in cell x * kCells / size. The quotient is carried from texel to
// texel, so there is no division.
std::vector<Run> first_level_runs(uint32_t size) {
    std::vector<Run> runs;
    runs.reserve(std::min(size, kCells));
    uint32_t cell = 0, rest = 0;
    for (uint32_t x = 0; x < size; ++x) {
        add_run(runs, x, 1u << cell);
        for (rest += kCells; rest >= size; rest -= size) ++cell;
    }
    return runs;
}

// The runs of a further level's texels. With the margin (region.h fold_alpha_level) a sample that reads texel x of a
// level of `size` texels has its coordinate in [(x - 1.5) / size, (x + 2.5) / size), and a cell is 1/16 wide, so the
// cells are floor((2x - 3) * 8 / size) to floor((2x + 5) * 8 / size); the last is taken whole even when the range ends
// at its start. The numerators grow by 16 a texel, so the two quotients are carried and nothing is divided a texel.
std::vector<Run> read_runs(uint32_t size) {
    std::vector<Run> runs;
    runs.reserve(std::min(size, 4 * kCells));
    const int32_t texels = static_cast<int32_t>(size), half = static_cast<int32_t>(kCells / 2);
    int32_t first = floor_div(-3 * half, texels), last = floor_div(5 * half, texels);
    int32_t first_rest = -3 * half - first * texels, last_rest = 5 * half - last * texels;
    for (uint32_t x = 0; x < size; ++x) {
        add_run(runs, x, wrapped_cells(first, last));
        for (first_rest += 2 * half; first_rest >= texels; first_rest -= texels) ++first;
        for (last_rest += 2 * half; last_rest >= texels; last_rest -= texels) ++last;
    }
    return runs;
}

// Lowers `grid` by the texels of a level of `width` texels across: `down` and `across` are the runs of its rows and
// columns, and lower_row(y, column) lowers column[x] by the alpha of texel (x, y). Rows are asked for in order. Each
// aligned group of `same_rows` rows (a power of two) is alike, and one row of it in a run is enough.
template <typename LowerRow>
void lower_by_level(AlphaGrid& grid, uint32_t width, const std::vector<Run>& down, const std::vector<Run>& across,
                    uint32_t same_rows, LowerRow&& lower_row) {
    std::vector<uint8_t> column(width);
    uint32_t y = 0;
    for (const Run& rows_run : down) {
        std::memset(column.data(), 255, width);
        // y | (same_rows - 1) is the last row of y's group
        for (; y < rows_run.end; y = std::min((y | (same_rows - 1)) + 1, rows_run.end)) lower_row(y, column.data());
        uint8_t cells[kCells];
        std::memset(cells, 255, sizeof cells);
        uint8_t smallest_of_all = 255;
        uint32_t x = 0;
        for (const Run& columns_run : across) {
            uint8_t smallest = 255;
            for (; x < columns_run.end; ++x) smallest = std::min(smallest, column[x]);
            if (smallest == 255) continue;
            smallest_of_all = std::min(smallest_of_all, smallest);
            for (uint32_t left = columns_run.cells; left != 0; left &= left - 1) {
                uint8_t& cell = cells[__builtin_ctz(left)];
                cell = std::min(cell, smallest);
            }
        }
        if (smallest_of_all == 255) continue;
        for (uint32_t left = rows_run.cells; left != 0; left &= left - 1)
            rows::lower_column(cells, kCells, grid.smallest[__builtin_ctz(left)]);
    }
}

bool is_block_format(gpu::Format format) {
    return format == gpu::FORMAT_BC1 || format == gpu::FORMAT_BC2 || format == gpu::FORMAT_BC3;
}

// The alphas of the block rows of a level, decoded a row of blocks at a time (rows are asked for in order). With
// `block_smallest`, each texel of a block takes the block's smallest alpha (of all its 16, past the level's edge too),
// else its own.
class BlockRows {
public:
    BlockRows(gpu::Format format, const uint8_t* data, uint32_t width, uint32_t row_pitch, bool block_smallest)
        : format_(format), data_(data), columns_((width + 3) / 4), pitch_(row_pitch), smallest_(block_smallest),
          texels_(static_cast<size_t>(columns_) * 4 * 4) {}

    // The alphas of texel row y, from the left edge.
    const uint8_t* row(uint32_t y) {
        if (y / 4 != decoded_) {
            decoded_ = y / 4;
            decode(data_ + static_cast<size_t>(decoded_) * pitch_);
        }
        // the blocks' smallest are the same on all four of a block's rows: only one row is made of them
        return texels_.data() + (smallest_ ? 0 : static_cast<size_t>(y % 4) * columns_ * 4);
    }

private:
    void decode(const uint8_t* blocks) {
        const uint32_t block_bytes = format_ == gpu::FORMAT_BC1 ? 8 : 16, stride = columns_ * 4;
        uint8_t (*block_min)(const uint8_t*, uint32_t, uint32_t, uint32_t) =
            format_ == gpu::FORMAT_BC1 ? &min_alpha_bc1 : format_ == gpu::FORMAT_BC2 ? &min_alpha_bc2 : &min_alpha_bc3;
        for (uint32_t x = 0; x < columns_; ++x, blocks += block_bytes) {
            if (smallest_) {
                const uint32_t four = block_min(blocks, 4, 4, block_bytes) * 0x01010101u;
                std::memcpy(&texels_[x * 4], &four, 4);
                continue;
            }
            uint8_t alphas[16];
            block_alphas(format_, blocks, alphas);
            for (uint32_t line = 0; line < 4; ++line)
                std::memcpy(&texels_[line * stride + x * 4], alphas + 4 * line, 4);
        }
    }

    const gpu::Format format_;
    const uint8_t* const data_;
    const uint32_t columns_, pitch_;
    const bool smallest_;
    std::vector<uint8_t> texels_;   // four rows of columns_ * 4 alphas
    uint32_t decoded_ = ~0u;
};

}  // namespace

bool build_alpha_grid(AlphaGrid& grid, gpu::Format format, const uint8_t* data, uint32_t width, uint32_t height,
                      uint32_t row_pitch) {
    if (width == 0 || height == 0) return false;
    std::memset(grid.smallest, 255, sizeof grid.smallest);
    if (format != gpu::FORMAT_BGRA8 && !is_block_format(format)) return false;
    const std::vector<Run> down = first_level_runs(height), across = first_level_runs(width);
    if (format == gpu::FORMAT_BGRA8) {
        lower_by_level(grid, width, down, across, 1, [data, width, row_pitch](uint32_t y, uint8_t* column) {
            rows::lower_column_bgra8(data + static_cast<size_t>(y) * row_pitch, width, column);
        });
    } else {
        // every cell a texel of the block is in gets the block's smallest, so a block's four rows are alike
        BlockRows blocks(format, data, width, row_pitch, true);
        lower_by_level(grid, width, down, across, 4, [&blocks, width](uint32_t y, uint8_t* column) {
            rows::lower_column(blocks.row(y), width, column);
        });
    }
    return true;
}

bool fold_alpha_level(AlphaGrid& grid, gpu::Format format, const uint8_t* data, uint32_t width, uint32_t height,
                      uint32_t row_pitch) {
    if (width == 0 || height == 0) return false;
    if (format != gpu::FORMAT_BGRA8 && !is_block_format(format)) return false;
    const std::vector<Run> down = read_runs(height), across = read_runs(width);
    if (format == gpu::FORMAT_BGRA8) {
        lower_by_level(grid, width, down, across, 1, [data, width, row_pitch](uint32_t y, uint8_t* column) {
            rows::lower_column_bgra8(data + static_cast<size_t>(y) * row_pitch, width, column);
        });
    } else {
        BlockRows blocks(format, data, width, row_pitch, false);
        lower_by_level(grid, width, down, across, 1, [&blocks, width](uint32_t y, uint8_t* column) {
            rows::lower_column(blocks.row(y), width, column);
        });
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

std::array<int8_t, 4> coordinate_attributes(const SourceLines& vertex_source) {
    for (const std::string_view line : vertex_source)
        if (starts(line, "o.t0 = oT0;")) return program_source(vertex_source);
    return fixed_function_source(vertex_source);
}

}  // namespace jet2::gxm
