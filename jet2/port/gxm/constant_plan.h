// Which rows of a vertex program's constants a draw can read, so that the device writes only those into the frame slot
// (encode.h). Two sides:
//   the program's (constant_plan, once at CreateShader): from the HLSL the game's device makes of it (Jet2
//     host/shaders.cpp ProgramVertexSource, one statement an instruction of the NV2A program, and FixedVertexSource):
//     the rows it names, and for a read through a0, the offsets and where a0 comes from;
//   the geometry's (address_columns, once when the geometry is kept): the distinct values of every vertex component
//     some program takes its address from.
// address_rows puts the two together with the draw's scale constant. Everything the analysis does not know claims more:
// a row too many costs a copy, a row too few is a wrong picture.
//
// The bank's program is compiled from the same source. The translation's one change that moves a read is the clamp of
// a0 (tools/jet2shaders/translate.py rule_relative_reads): a read past the registers takes the nearest register, not
// zero, and both are claimed.
#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

#include "constant_rows.h"

namespace jet2::gxm {

// JET2_GXM_ROWS.
enum class RowsMode : uint8_t {
    kMesh,     // the rows the program names, and for a read through a0 those this geometry's addresses reach
    kAll,      // every row of the buffer
    kCheck,    // as mesh, and in a shot frame a second block with every row, the first with the others NaN
};
RowsMode rows_mode_named(const char* name);   // null or anything else: kMesh

// Where one load of a0 takes its value from: a component of a vertex attribute, times a constant or as it is.
struct AddressSource {
    uint8_t slot = 0;        // the float4 of the kept vertices
    uint8_t component = 0;
    bool negate = false;
    bool scaled = false;     // times the plan's scale constant

    bool operator==(const AddressSource& other) const {
        return slot == other.slot && component == other.component && negate == other.negate && scaled == other.scaled;
    }
};

struct ConstantPlan {
    static constexpr uint32_t kNoScale = ~0u;

    bool known = false;          // false: every row of the buffer
    bool relative = false;       // it reads c[] through a0
    bool narrow = false;         // and a0 is plainly a vertex input: address_rows may narrow the claim
    bool zero_address = false;   // a read through a0 comes before the first load of it
    uint32_t rows = 0;           // of the buffer's layout
    RowSet claim;                // the rows named, and with `relative` every row of c[]
    RowSpans claim_spans;        // of `claim`, made with it
    RowSet fixed;                // the rows named
    uint16_t first_constant = 0; // c[0]'s row
    uint16_t constants = 0;      // c[]'s size
    std::vector<uint16_t> offsets;          // of the reads through a0, ascending
    std::vector<AddressSource> sources;     // of the loads of a0
    uint32_t scale_at = kNoScale;           // where the draw's constants hold the scale
    uint64_t columns = 0;                   // bit slot * 4 + component: the vertex values address_rows needs
};

// The plan of a vertex program's HLSL, whose vertices supply `attributes` (gpu::Device::CreateShader).
ConstantPlan constant_plan(std::string_view source, uint16_t attributes);

// A geometry's values of one vertex component.
struct AddressColumn {
    uint8_t column = 0;          // slot * 4 + component
    std::vector<float> values;   // distinct, by their bits
};
constexpr uint32_t kMaxAddressValues = 64;

// The columns of `wanted` (ConstantPlan::columns) in vertices of `stride` bytes of float4s. A column with a NaN or
// more than kMaxAddressValues values is left out: its draws take the whole palette.
std::vector<AddressColumn> address_columns(const float* vertices, uint32_t stride, uint32_t count, uint64_t wanted);

// The rows a draw with `plan` (narrow) reads from vertices with `columns` and the scale constant `scale`. False when
// they cannot be told: a column the geometry has not, or an address far outside the registers.
bool address_rows(const ConstantPlan& plan, const std::vector<AddressColumn>& columns, float scale, RowSet& rows);

// Kept with a geometry: the rows of the program and scale it was last drawn with.
struct RowMemo {
    const void* program = nullptr;
    uint32_t scale = 0;          // the scale constant's bits
    bool whole = false;          // every row of c[]
    RowSet rows;
    RowSpans spans;              // of `rows`, made with them
};

}  // namespace jet2::gxm
