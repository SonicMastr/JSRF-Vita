#include "footprints.h"

#include "game/global.h"
#include "math/math.h"
#include "matrix/matrix.h"
#include "media/media.h"
#include "xapi/heap.h"

namespace game::footprints {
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

void float_at_ecx_if_set(const FootprintCall& call, Footprint& out) {
    if (call.ecx) out.add(call.ecx, 4);
}

void vector3_at_ecx_if_set(const FootprintCall& call, Footprint& out) {
    if (call.ecx) out.add(call.ecx, sizeof(Vector3));
}

void segment_at_first_argument(const FootprintCall& call, Footprint& out) {
    out.add(call.stack[0], sizeof(math::Segment));
}

void ray_at_first_argument(const FootprintCall& call, Footprint& out) {
    out.add(call.stack[0], offsetof(math::Segment, unused1));
}

void triangle_at_first_argument(const FootprintCall& call, Footprint& out) {
    out.add(call.stack[0], offsetof(math::Triangle, unused));
}

void triangle_and_vertices_at_first_argument(const FootprintCall& call, Footprint& out) {
    out.add(call.stack[0], sizeof(math::Triangle));
}

void two_vector3s_if_set(const FootprintCall& call, Footprint& out) {
    if (call.stack[0]) out.add(call.stack[0], sizeof(Vector3));
    if (call.stack[1]) out.add(call.stack[1], sizeof(Vector3));
}

void three_dwords_at_first_argument(const FootprintCall& call, Footprint& out) {
    out.add(call.stack[0], 12);
}

void current_and_rotation_matrix(const FootprintCall&, Footprint& out) {
    out.add(current_address(), sizeof(matrix::Matrix));
    out.add(global<xmem::GuestAddr>(0x0022E600), sizeof(matrix::Matrix));
}

void uncommitted_range_returned(const FootprintCall& call, Footprint& out) {
    out.add(call.stack[1], 12);
    out.add(xapi::segment_at(call.stack[0]).heap + uint32_t(offsetof(xapi::Heap, unused_uncommitted_ranges)), 4);
}

void probes_of_zone_list_at_ecx(const FootprintCall& call, Footprint& out) {
    constexpr uint32_t kFirst = uint32_t(offsetof(media::Probe, inside));
    constexpr uint32_t kSize = uint32_t(offsetof(media::Probe, link)) - kFirst;   // inside and the settings
    if (call.ecx == 0) return;
    uint32_t count = 0;
    xmem::GuestAddr low = 0xFFFFFFFF, high = 0;
    for (xmem::GuestAddr p = global<media::ZoneList>(call.ecx).probes; p != 0; p = global<media::Probe>(p).next) {
        ++count;
        if (p < low) low = p;
        if (p > high) high = p;
    }
    if (count <= Footprint::kMaxRegions) {
        for (xmem::GuestAddr p = global<media::ZoneList>(call.ecx).probes; p != 0; p = global<media::Probe>(p).next)
            out.add(p + kFirst, kSize);
    } else {
        out.add(low + kFirst, high - low + kSize);
    }
}

void part_table_at_first_argument(const FootprintCall& call, Footprint& out) {
    if (call.stack_count < 1 || call.stack[0] == 0) return;
    const media::PartTableHeader& header = global<media::PartTableHeader>(call.stack[0]);
    out.add(call.stack[0] + uint32_t(offsetof(media::PartTableHeader, parts)), 4);
    if (header.part_count != 0)
        out.add(call.stack[0] + header.parts, header.part_count * uint32_t(sizeof(media::Part)));
}

void nothing(const FootprintCall&, Footprint&) {}

}  // namespace game::footprints
