#include "matrix_footprints.h"

#include "game/global.h"
#include "matrix/matrix.h"

namespace game::matrix_footprints {
namespace {

// The current cell's guest address (the value of 0x00264C04) and the current matrix's (the cell's value).
xmem::GuestAddr cell_address() {
    return global<xmem::GuestAddr>(matrix::kCurrentCellPointer);
}
xmem::GuestAddr current_address() {
    return global<xmem::GuestAddr>(cell_address());
}

}  // namespace

void current_matrix(const FootprintCall&, Footprint& out) {
    out.add(current_address(), sizeof(matrix::Matrix));
}

void current_and_scratch(const FootprintCall&, Footprint& out) {
    out.add(current_address(), sizeof(matrix::Matrix));
    out.add(global<xmem::GuestAddr>(matrix::kScratchMatrix), sizeof(matrix::Matrix));
}

void next_matrix(const FootprintCall&, Footprint& out) {
    out.add(current_address() + sizeof(matrix::Matrix), sizeof(matrix::Matrix));
    out.add(cell_address(), 4);
}

void current_cell(const FootprintCall&, Footprint& out) {
    out.add(cell_address(), 4);
}

void matrix_at_ecx(const FootprintCall& call, Footprint& out) {
    out.add(call.ecx, sizeof(matrix::Matrix));
}

void vector3_at_ecx(const FootprintCall& call, Footprint& out) {
    out.add(call.ecx, sizeof(matrix::Vector3));
}

void point_batch_outputs(const FootprintCall& call, Footprint& out) {
    const matrix::PointBatch& batch = *xmem::host<matrix::PointBatch>(call.ecx);
    const uint32_t count = call.edx;
    if (count == 0) return;   // the original would run 2^32 times (game/src/matrix/transform.cpp)
    out.add(batch.out, (count - 1) * batch.out_stride + 16);
}

void nothing(const FootprintCall&, Footprint&) {}

}  // namespace game::matrix_footprints
