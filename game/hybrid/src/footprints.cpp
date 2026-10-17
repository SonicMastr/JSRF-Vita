#include "footprints.h"

#include <algorithm>
#include <cstddef>

#include "game/global.h"
#include "math/math.h"
#include "matrix/matrix.h"
#include "media/media.h"
#include "task/task.h"
#include "text/text.h"
#include "xapi/heap.h"

namespace game::footprints {
void nibble_decoder_outputs(const FootprintCall& call, Footprint& out) {
    if (!call.stack || call.stack_count < 8) {
        out.overflowed = true;
        return;
    }
    const auto add_span = [&](uint32_t address, uint64_t bytes) {
        // A/B cannot snapshot a wrapped guest run. Stop instead of silently
        // truncating the decoder's maximum output footprint (M9-D7).
        if (bytes > UINT32_MAX || uint64_t(address) + bytes > (uint64_t(1) << 32))
            out.overflowed = true;
        else
            out.add(address, uint32_t(bytes));
    };
    const uint32_t count = call.stack[1];
    // 0x00144F91-0x00144FA7 tests the signed pair count. Each positive pair
    // writes 32 signed words/channel; an odd trailing block is not decoded.
    if (count >= 2 && count < 0x80000000u) {
        const uint64_t pcm_bytes = uint64_t(count / 2) * 64;
        add_span(call.stack[2], pcm_bytes);
        add_span(call.stack[4], pcm_bytes);
    }
    // 0x001451DC-0x001451F7 flushes both two-word histories. Marker exits
    // skip that flush; retaining unchanged regions is safe for ordinary calls.
    add_span(call.stack[3], 4);
    add_span(call.stack[5], 4);
}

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

void text_colour(const FootprintCall& call, Footprint& out) {
    const uint32_t layer = xmem::host<text::TextPrinter>(call.ecx)->layer;
    out.add(call.ecx + uint32_t(offsetof(text::TextPrinter, colour)) + layer * 4, 4);
}

void text_layer_lists(const FootprintCall& call, Footprint& out) {
    const uint32_t layer = xmem::host<text::TextPrinter>(call.ecx)->layer;
    const uint32_t size = uint32_t(sizeof(text::TextLayer));
    out.add(call.ecx + uint32_t(offsetof(text::TextPrinter, layers)) + layer * size, size);
}

void checkpoint_at_cursor(const FootprintCall& call, Footprint& out) {
    const text::Checkpoints& checkpoints = *xmem::host<text::Checkpoints>(call.ecx);
    out.add(call.ecx + uint32_t(offsetof(text::Checkpoints, cursor)), 4);
    const uint32_t size = uint32_t(sizeof(text::Checkpoint));
    out.add(checkpoints.entries + checkpoints.cursor * size, size);
}

void game_checkpoint_at_cursor(const FootprintCall&, Footprint& out) {
    const xmem::GuestAddr checkpoints = task::find_in_game(text::kCheckpointsTask);
    if (checkpoints != 0) checkpoint_at_cursor(FootprintCall{checkpoints, 0, nullptr, 0}, out);
}

void game_printer_scale(const FootprintCall&, Footprint& out) {
    const xmem::GuestAddr printer = task::find_in_game(text::kTextPrinterTask);
    if (printer != 0) out.add(printer + uint32_t(offsetof(text::TextPrinter, scale)), 8);
}

void light_vectors(const FootprintCall& call, Footprint& out) {
    next_matrix(call, out);
    const xmem::GuestAddr scene = global<xmem::GuestAddr>(text::kSceneObject);
    out.add(scene + text::kSceneLightVector, 0x10 + uint32_t(sizeof(Vector3)));   // +0x578 to +0x594
}

void nothing(const FootprintCall&, Footprint&) {}

void clustered_regions(std::vector<uint32_t> addresses, uint32_t size, uint32_t regions, Footprint& out) {
    std::sort(addresses.begin(), addresses.end());
    addresses.erase(std::unique(addresses.begin(), addresses.end()), addresses.end());
    // The gaps between neighbours, widest first (the lower one first among equals): the first `regions - 1` are cuts.
    std::vector<size_t> gaps(addresses.size() - 1);
    for (size_t i = 0; i < gaps.size(); ++i) gaps[i] = i;   // gap i lies between addresses[i] and addresses[i + 1]
    std::stable_sort(gaps.begin(), gaps.end(), [&](size_t a, size_t b) {
        return addresses[a + 1] - addresses[a] > addresses[b + 1] - addresses[b];
    });
    gaps.resize(std::min<size_t>(gaps.size(), regions - 1));
    std::sort(gaps.begin(), gaps.end());
    size_t first = 0;
    for (size_t cut : gaps) {
        out.add(addresses[first], addresses[cut] - addresses[first] + size);
        first = cut + 1;
    }
    out.add(addresses[first], addresses.back() - addresses[first] + size);
}

}  // namespace game::footprints
