// The texture stage modes and matrices of the render device (render.h): 0x00159700, 0x00159860 and 0x00159890. The
// modes are kept per stage in the dwords at 0x002650F0; the device's slot 0x150 applies one, its slot 0x74 a matrix.
#include "game/global.h"
#include "game/guest.h"
#include "game/sse_arithmetic.h"
#include "render/render.h"

namespace game::render {

namespace {

constexpr uint32_t kSetStageModeSlot = 0x150;   // device(stage, constant)
constexpr uint32_t kStateRecordSlot = 0x24;     // device(index, 0): the address of a record of three floats
constexpr uint32_t kSetStageMatrixSlot = 0x74;  // device(stage, block)

// The 2x4 block 0x00159890 builds for slot 0x74: four rows of two floats, 0x10 bytes apart.
constexpr xmem::GuestAddr kMatrixBlock = 0x0022E9C0;

// The constants 0x00159700's cases pass to slot 0x150, by mode (the jump table at 0x00159838 and the MOV [ESP+0xC]
// of each case).
constexpr uint32_t kModeConstants[9] = {0x00000000, 0x00010002, 0x00020002, 0x00020002, 0x00010002,
                                        0x00010002, 0x00010002, 0x00000002, 0x00020103};

uint32_t& stage_mode(uint32_t stage) {
    return global<uint32_t>(kStageModes + stage * 4);
}

uint32_t& block_cell(uint32_t byte_offset) {
    return global<uint32_t>(kMatrixBlock + byte_offset);
}

float load_float(xmem::GuestAddr address) {
    return detail::float_from_bits(global<uint32_t>(address));
}

// FLD dword a; FMUL dword b; FSTP dword: the product at the x87's 53 bits (exact for two floats), rounded to a float.
void store_product(uint32_t block_offset, float a, float b) {
    block_cell(block_offset) = detail::float_bits(float(double(a) * double(b)));
}

// FLD dword; FCHS; FSTP dword: FLD turns a signalling NaN into a quiet one; the sign flips; the rest is exact.
void store_negated(uint32_t block_offset, xmem::GuestAddr source) {
    uint32_t bits = global<uint32_t>(source);
    if (detail::float_is_nan_bits(bits)) bits |= 0x00400000u;
    block_cell(block_offset) = bits ^ 0x80000000u;
}

// Modes 4 and 5 (0x001598AF and 0x0015996F): the device's record is three floats p; the block is the products of p
// with the matrix's first and third cells.
void build_product_block(xmem::GuestAddr record, xmem::GuestAddr matrix) {
    store_product(0x00, load_float(record), load_float(matrix));
    store_product(0x04, load_float(record), load_float(matrix + 8));
    store_product(0x10, load_float(matrix), load_float(record + 4));
    store_product(0x14, load_float(record + 4), load_float(matrix + 8));
    store_product(0x20, load_float(record + 8), load_float(matrix));
    store_product(0x24, load_float(record + 8), load_float(matrix + 8));
    block_cell(0x30) = global<uint32_t>(matrix + 4);
    block_cell(0x34) = global<uint32_t>(matrix + 12);
}

uint32_t apply_block(uint32_t stage) {
    // 0x00159B18: MOV EAX,[0x00265110]; MOV ECX,[EAX]; PUSH 0x0022E9C0; PUSH ESI; PUSH EAX; CALL [ECX+0x74].
    const xmem::GuestAddr device = render_device();
    return guest::call_stdcall(guest::virtual_target(device, kSetStageMatrixSlot), {device, stage, kMatrixBlock});
}

}  // namespace

// 0x00159860: PUSH 0; PUSH stage; MOV [stage*4+0x002650F0],0; ... CALL [EDX+0x150] with the device first.
uint32_t clear_stage_mode(xmem::GuestAddr /*self*/, uint32_t stage) {
    const xmem::GuestAddr device = render_device();
    stage_mode(stage) = 0;
    return guest::call_stdcall(guest::virtual_target(device, kSetStageModeSlot), {device, stage, 0});
}

// 0x00159700: the mode is stored before the range test (MOV [EAX*4+0x2650F0],ECX; CMP ECX,8; JA 0x0015982D), then the
// jump table at 0x00159838 picks the constant. Each case rewrites the stack as (device, stage, constant) and jumps to
// the slot, so the slot returns to the caller and pops its three dwords: a call here.
uint32_t set_stage_mode(xmem::GuestAddr /*self*/, uint32_t stage, uint32_t mode) {
    stage_mode(stage) = mode;
    if (mode > 8) return kInvalidArgument;
    const xmem::GuestAddr device = render_device();
    return guest::call_stdcall(guest::virtual_target(device, kSetStageModeSlot), {device, stage, kModeConstants[mode]});
}

// 0x00159890: EAX = the stage's stored mode - 1 selects a case of the jump table at 0x00159B44 (an unsigned compare
// with 7). Out of range jumps to 0x00159B3E, which returns EAX: the mode minus one.
uint32_t set_stage_matrix(xmem::GuestAddr /*self*/, uint32_t stage, xmem::GuestAddr matrix) {
    const uint32_t mode = stage_mode(stage);
    switch (mode) {
    case 1:
    case 2:
        // 0x0015991A (mode 1) and 0x001599EB (mode 2) are the same code: the matrix's cell 0, zeros, the third cell
        // negated and cells 1 and 3 (the table of the cases the original keeps as separate copies).
        block_cell(0x00) = global<uint32_t>(matrix);
        block_cell(0x04) = 0;
        block_cell(0x10) = 0;
        block_cell(0x20) = 0;
        store_negated(0x14, matrix + 8);
        block_cell(0x24) = 0;
        block_cell(0x30) = global<uint32_t>(matrix + 4);
        block_cell(0x34) = global<uint32_t>(matrix + 12);
        return apply_block(stage);
    case 3:
        // 0x00159A3F: as above with the negated cell in the third row.
        block_cell(0x00) = global<uint32_t>(matrix);
        block_cell(0x04) = 0;
        block_cell(0x10) = 0;
        block_cell(0x14) = 0;
        block_cell(0x20) = 0;
        store_negated(0x24, matrix + 8);
        block_cell(0x30) = global<uint32_t>(matrix + 4);
        block_cell(0x34) = global<uint32_t>(matrix + 12);
        return apply_block(stage);
    case 4:
    case 5: {
        // 0x001598AF (mode 4, record 7) and 0x0015996F (mode 5, record 8).
        const xmem::GuestAddr device = render_device();
        const xmem::GuestAddr record =
            guest::call_stdcall(guest::virtual_target(device, kStateRecordSlot), {device, mode == 4 ? 7u : 8u, 0});
        build_product_block(record, matrix);
        return apply_block(stage);
    }
    case 6:
        // 0x00159A82: the first eight cells, two to a row.
        block_cell(0x00) = global<uint32_t>(matrix);
        block_cell(0x04) = global<uint32_t>(matrix + 0x10);
        block_cell(0x10) = global<uint32_t>(matrix + 4);
        block_cell(0x14) = global<uint32_t>(matrix + 0x14);
        block_cell(0x20) = global<uint32_t>(matrix + 8);
        block_cell(0x24) = global<uint32_t>(matrix + 0x18);
        block_cell(0x30) = global<uint32_t>(matrix + 0x0C);
        block_cell(0x34) = global<uint32_t>(matrix + 0x1C);
        return apply_block(stage);
    case 7:
        // 0x00159ACD: six cells and a zero row.
        block_cell(0x00) = global<uint32_t>(matrix);
        block_cell(0x04) = global<uint32_t>(matrix + 0x0C);
        block_cell(0x10) = global<uint32_t>(matrix + 4);
        block_cell(0x14) = global<uint32_t>(matrix + 0x10);
        block_cell(0x20) = global<uint32_t>(matrix + 8);
        block_cell(0x24) = global<uint32_t>(matrix + 0x14);
        block_cell(0x30) = 0;
        block_cell(0x34) = 0;
        return apply_block(stage);
    case 8: {
        // 0x00159B2E: the caller's own matrix.
        const xmem::GuestAddr device = render_device();
        return guest::call_stdcall(guest::virtual_target(device, kSetStageMatrixSlot), {device, stage, matrix});
    }
    default:
        return mode - 1;
    }
}

}  // namespace game::render
