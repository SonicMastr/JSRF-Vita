// The native collision gather, 0x000163D0 (collision_gather.h). Ported from the private qualified candidate of runs
// 283 and 342 (M16 native-collision note). Comments cite the original's addresses; register names are the original's,
// kept in the Cpu where the original keeps them, because helpers and the caller see them.
#include "collision_gather.h"

#include <game/recomp/ops.h>
#include <xmem/thread_tag.h>

#include <cstring>

namespace native::collision_gather {
namespace {

using game::recomp::Cpu;
using game::recomp::load32;

constexpr uint32_t kTriangleRecordBytes = 0x108;   // 0x000165C5, 0x000166EE: the result record's size
constexpr uint32_t kObjectBytes = 0x10AC;          // the object's fields the body reads, up to +0x10A8
constexpr uint32_t kQueryBytes = 0x44;             // a query, up to its next link at +0x40
constexpr uint32_t kGroupBytes = 0x20;
constexpr uint32_t kLeafBytes = 0x70;
constexpr uint32_t kVertexBytes = 16;              // the transformed vertex buffer's stride (+0x10A0, +0x10A4)
constexpr uint32_t kVertexBufferBytes = 1024 * kVertexBytes;   // ten-bit vertex indices
constexpr uint32_t kMatrixCellPointer = 0x00264C04;   // the matrix stack's current cell (game/src/matrix)
constexpr uint32_t kMatrixBytes = 128;
// The body's stack frame and the original's: the 0x50-byte aligned frame and its saves, below the caller's ESP.
constexpr uint32_t kFrameReach = 0x200;

// Where overlap() reads a bounding box's six floats (box) and a query's (query): min x, max x, min z, max z, min y,
// max y, in the original's compare order (0x00016426..0x0001648D).
constexpr unsigned kBoxOffsets[6] = {0, 12, 8, 20, 4, 16};
constexpr unsigned kQueryOffsets[6] = {20, 8, 28, 16, 24, 12};

// A packed triangle's bounding box (0x000165EF..0x00016681): for each of the box's six floats, in the record's order
// (min x, min y, min z, max x, max y, max z), where its two-bit vertex selector sits in the triangle's flags and which
// coordinate of the selected vertex it copies. At namespace scope on purpose: as constexpr locals of packed_triangles,
// GCC at -Os copied both tables (48 bytes) from .rodata to the stack for every triangle that passed the mask and read
// them straight back, the hottest instruction of the whole body in both Vita captures (M16 native-collision note).
constexpr unsigned kBoxSelectorShifts[6] = {16, 20, 24, 18, 22, 26};
constexpr unsigned kBoxVertexCoordinates[6] = {0, 4, 8, 0, 4, 8};

#if defined(_MSC_VER)
#define COLLISION_INLINE __forceinline
#else
#define COLLISION_INLINE inline __attribute__((always_inline))
#endif

// A guest dword store. The whole body stays readable code; only this four-byte edge is forced inline, because at -Os
// GCC for ARM otherwise outlined store32 at every coordinate. TrackWrites = true keeps M13-D11's contract: the hook,
// when there is one, sees the write before it happens, and it is reloaded for every write, because a hook may replace
// or clear itself (game/recomp/cpu.h note_write). Only packed_triangles chooses TrackWrites = false, once, when no
// hook is installed.
template <bool TrackWrites = true>
COLLISION_INLINE void write_word(uint32_t address, uint32_t value) {
    if constexpr (TrackWrites) {
        if (game::recomp::g_write_hook) game::recomp::g_write_hook(address, 4);
    }
    std::memcpy(xmem::host<uint8_t>(address), &value, 4);
}

// A read hint for the guest bytes at `address`: PLD never faults, whatever the address, and nothing is read. Nothing on
// a compiler without GCC's builtin.
COLLISION_INLINE void prefetch_guest(uint32_t address) {
#if defined(__GNUC__)
    __builtin_prefetch(game::recomp::host(address));
#else
    (void)address;
#endif
}

// An x87 FLD of a float operand: a denormal sets DE, even when the comparison that follows rejects the box. This is
// game::recomp::x87_f32's rule (game/recomp/ops.h), written out on purpose: when x87_f32 was only `inline`, GCC at -Os
// for ARM called it out of line twice per axis, twelve calls per overlap() with the operands widened to double and
// compared in VFP double precision. Written here, the compiler compares the two floats directly (a float widened to
// double compares exactly as the float does) and overlap() makes no call, as in the private run-342 body (M16
// native-collision note, "Stage A versus prod417"); x87_f32 is now forced inline, but its rare operands still call
// out of line (spec M18 T5.2). Keep it equal to x87_f32: tests/native/test_collision_gather.cpp
// checks DE and every exceptional coordinate against the translation. It leaves out x87_f32's quieting of a
// signalling NaN on purpose: this value is only compared, and a signalling and a quiet NaN compare alike (unordered);
// the coordinate that is stored (the FLD/FSTP below) goes through x87_f32 itself.
COLLISION_INLINE double operand(Cpu& c, uint32_t address) {
    const uint32_t bits = load32(address);
    if ((bits & 0x7F800000u) == 0 && (bits & 0x007FFFFFu) != 0) c.x87_status |= game::recomp::kX87Denormal;
    return double(game::recomp::as_f32(bits));
}

// Whether [address, address + size) is non-null and inside guest memory.
bool contains(uint32_t address, uint64_t size, uint32_t guest_bytes) {
    return address != 0 && uint64_t(address) + size <= guest_bytes;
}
bool intersects(uint32_t first, uint64_t first_bytes, uint32_t second, uint64_t second_bytes) {
    return uint64_t(first) < uint64_t(second) + second_bytes && uint64_t(second) < uint64_t(first) + first_bytes;
}

// Whether the native body may run on this object. It rereads the whole hierarchy on every call (nothing is cached),
// and its limits only choose the original: they never change what the game traverses. Everything the body keeps in
// locals across writes must not be written by the body itself (the output, the frame, the object's counters), so each
// such source is checked against those.
bool qualified(const Cpu& c, uint32_t guest_bytes) {
    const uint32_t object = c.ecx;
    if (!contains(object, kObjectBytes, guest_bytes) || c.esp < kFrameReach || !contains(c.esp, 4, guest_bytes))
        return false;
    // A source the body reads must not be written by it: not the frame, not the object.
    const auto stable_source = [&](uint32_t address, uint64_t size) {
        return !intersects(address, size, c.esp - kFrameReach, kFrameReach + 4) &&
               !intersects(address, size, object, kObjectBytes);
    };
    uint64_t query_count = 0, total_triangles = 0;
    for (uint32_t q = load32(object + 0x1C); q; q = load32(q + 0x40)) {
        if (++query_count > 4096 || !contains(q, kQueryBytes, guest_bytes)) return false;
    }
    // No query: the body only saves and restores the frame (0x000163E9 falls through to the epilogue).
    if (!query_count) return true;

    // 0x001BABA3..0x001BABAB and 0x001BABE8..0x001BABED: the vertex-transform descriptor's output, source, and the
    // two strides. Only the 16-byte output into the object's own buffer is admitted.
    const uint32_t vertex_data = load32(object + 0x10A8);
    if (load32(object + 0x1098) != vertex_data || load32(object + 0x10A0) != kVertexBytes ||
        load32(object + 0x10A4) != kVertexBytes || !contains(vertex_data, kVertexBufferBytes, guest_bytes) ||
        !stable_source(vertex_data, kVertexBufferBytes) || !contains(kMatrixCellPointer, 4, guest_bytes))
        return false;
    const uint32_t matrix_cell = load32(kMatrixCellPointer);
    if (!contains(matrix_cell, 4, guest_bytes) || !stable_source(matrix_cell, 4)) return false;
    const uint32_t matrix = load32(matrix_cell);
    if (!contains(matrix, kMatrixBytes, guest_bytes) || !stable_source(matrix, kMatrixBytes) ||
        intersects(matrix, kMatrixBytes, vertex_data, kVertexBufferBytes))
        return false;
    // Metadata must not change under the helpers either: the vertex transform writes the vertex buffer, push and pop
    // the matrix cell and the matrix.
    const auto metadata_stable = [&](uint32_t address, uint64_t size) {
        return stable_source(address, size) && !intersects(address, size, vertex_data, kVertexBufferBytes) &&
               !intersects(address, size, matrix_cell, 4) && !intersects(address, size, matrix, kMatrixBytes);
    };
    for (uint32_t q = load32(object + 0x1C); q; q = load32(q + 0x40))
        if (!metadata_stable(q, kQueryBytes)) return false;

    // The mesh hierarchy: a list of nodes (+0 mesh, +4 next), each mesh (+0 groups, +4 count) of 32-byte groups
    // (+0x18 leaves, +0x1C count) of 0x70-byte leaves (+0x58 source vertices, +0x5C count, +0x60 packed triangles,
    // +0x64 count), each triangle 8 bytes (+0 three ten-bit indices, +4 flags).
    uint32_t lists = 0;
    for (uint32_t node = load32(object + 0x10); node; node = load32(node + 4)) {
        if (++lists > 4096 || !contains(node, 8, guest_bytes) || !metadata_stable(node, 8)) return false;
        const uint32_t mesh = load32(node);
        if (!contains(mesh, 8, guest_bytes) || !metadata_stable(mesh, 8)) return false;
        const uint32_t groups = load32(mesh), group_count = load32(mesh + 4);
        if (group_count > 65536) return false;
        if (group_count && (!contains(groups, uint64_t(group_count) * kGroupBytes, guest_bytes) ||
                            !metadata_stable(groups, uint64_t(group_count) * kGroupBytes)))
            return false;
        for (uint32_t g = 0; g < group_count; ++g) {
            const uint32_t group = groups + g * kGroupBytes;
            const uint32_t leaves = load32(group + 0x18), leaf_count = load32(group + 0x1C);
            if (leaf_count > 65536) return false;
            if (leaf_count && (!contains(leaves, uint64_t(leaf_count) * kLeafBytes, guest_bytes) ||
                               !metadata_stable(leaves, uint64_t(leaf_count) * kLeafBytes)))
                return false;
            for (uint32_t l = 0; l < leaf_count; ++l) {
                const uint32_t leaf = leaves + l * kLeafBytes;
                // A leaf's fields (+0x58..+0x67) lie on lines the game wrote long before, and the first read of each
                // leaf missed (the body's hottest instruction in the p12 heavy Razor capture, 2026-10-20). Hint leaf
                // l + 2's two lines, and leaf l + 1's first triangles: its fields came in with the hint a step ago
                // (the read stays inside the leaves checked above), and any_reserved_selector prefetches only ahead
                // of its own reads.
                if (l + 2 < leaf_count) {
                    prefetch_guest(leaf + 2 * kLeafBytes + 0x58);
                    prefetch_guest(leaf + 2 * kLeafBytes + 0x64);
                }
                if (l + 1 < leaf_count) prefetch_guest(load32(leaf + kLeafBytes + 0x60));
                const uint32_t packed = load32(leaf + 0x60), count = load32(leaf + 0x64);
                if (count > 1048576) return false;
                if (count && (!contains(packed, uint64_t(count) * 8, guest_bytes) ||
                              !metadata_stable(packed, uint64_t(count) * 8)))
                    return false;
                const uint32_t vertex_count = load32(leaf + 0x5C);
                if (!vertex_count || vertex_count > 1024 ||
                    !contains(load32(leaf + 0x58), uint64_t(vertex_count) * 16, guest_bytes))
                    return false;
                total_triangles += count;
                if (count && any_reserved_selector(game::recomp::host(packed), count)) return false;
            }
        }
    }

    // The output: at most one record per triangle and query, plus the one the original addresses past the last.
    const uint32_t output = load32(object + 0x48);
    const uint64_t output_bytes = (total_triangles * query_count + 1) * kTriangleRecordBytes;
    if (!contains(output, output_bytes, guest_bytes) || !contains(vertex_data, kVertexBufferBytes, guest_bytes) ||
        !stable_source(vertex_data, kVertexBufferBytes))
        return false;
    if (intersects(output, output_bytes, object, kObjectBytes) ||
        intersects(output, output_bytes, c.esp - kFrameReach, kFrameReach + 4) ||
        intersects(output, output_bytes, matrix_cell, 4) || intersects(output, output_bytes, matrix, kMatrixBytes) ||
        intersects(output, output_bytes, vertex_data, kVertexBufferBytes))
        return false;
    // No source may overlap the output, so the loop can keep decoded values in locals; it still reads every element
    // from guest memory where the original does.
    for (uint32_t q = load32(object + 0x1C); q; q = load32(q + 0x40))
        if (intersects(output, output_bytes, q, kQueryBytes)) return false;
    for (uint32_t node = load32(object + 0x10); node; node = load32(node + 4)) {
        const uint32_t mesh = load32(node), groups = load32(mesh), group_count = load32(mesh + 4);
        if (intersects(output, output_bytes, node, 8) || intersects(output, output_bytes, mesh, 8) ||
            intersects(output, output_bytes, groups, uint64_t(group_count) * kGroupBytes))
            return false;
        for (uint32_t g = 0; g < group_count; ++g) {
            const uint32_t group = groups + g * kGroupBytes;
            const uint32_t leaves = load32(group + 0x18), leaf_count = load32(group + 0x1C);
            if (intersects(output, output_bytes, leaves, uint64_t(leaf_count) * kLeafBytes)) return false;
            for (uint32_t l = 0; l < leaf_count; ++l) {
                const uint32_t leaf = leaves + l * kLeafBytes;
                const uint32_t packed = load32(leaf + 0x60), triangle_count = load32(leaf + 0x64);
                if (intersects(output, output_bytes, packed, uint64_t(triangle_count) * 8) ||
                    intersects(vertex_data, kVertexBufferBytes, packed, uint64_t(triangle_count) * 8))
                    return false;
            }
        }
    }
    return true;
}

// The six-axis box test against a query: 0x00016426..0x0001648D, 0x000164B7..0x0001651D, 0x0001667F..0x000166E2 and
// 0x000168F9..0x00016945. Each pair is FCOMP; FNSTSW AX; then for a minimum TEST AH,41 / JNE (pass on less, equal or
// unordered) and for a maximum TEST AH,05 / JNP (fail on less; pass on greater, equal or unordered: it tests parity,
// not <=). `register_result`: the hierarchy and grid copies leave the status word in AX, the packed one does not.
bool overlap(Cpu& c, uint32_t box, uint32_t query, bool register_result) {
    for (unsigned i = 0; i < 6; ++i) {
        const double left = operand(c, box + kBoxOffsets[i]);
        const double right = operand(c, query + kQueryOffsets[i]);
        const uint16_t conditions = game::recomp::x87_compare(left, right);
        const uint16_t status = game::recomp::x87_status_word(conditions, 0, c.x87_status);
        if (register_result) c.eax = (c.eax & 0xFFFF0000u) | status;
        const uint32_t ah = uint32_t(status >> 8);
        const bool pass = i % 2 == 0 ? (ah & 0x41) != 0 : game::recomp::parity(ah & 5);
        if (!pass) return false;
    }
    return true;
}

// One leaf's packed triangles, 0x0001654C..0x000167BA, entered with ESI = object, EDI = query, EBX = leaf and ESP at
// the frame. Every original scratch write stays, including those for triangles the mask or the box reject.
template <bool TrackWrites>
void packed_triangles(Cpu& c) {
    // The guest base in a register: through write_word and load32 GCC reloaded it after every store (it is a global a
    // guest store might change, as far as it knows), a dependent load in front of each access of this loop, the
    // gather's hottest code in the p15 heavy Razor capture (2026-10-20). Loads go through it either way; untracked
    // stores too, while a tracked store still goes through write_word, which calls the hook first. Same addresses,
    // same order.
    const game::recomp::DirectMemory mem;
    const auto load = [&mem](uint32_t address) { return mem.load32(address); };
    const auto store = [&mem](uint32_t address, uint32_t value) {
        if constexpr (TrackWrites)
            write_word<true>(address, value);
        else
            mem.store32(address, value);
    };
    const uint32_t frame = c.esp, object = c.esi, query = c.edi;
    const uint32_t leaf = c.ebx;
    // 0x0001654C..0x00016557: even an empty leaf sets the triangle counter.
    store(frame + 0x2C, 0);
    for (uint32_t index = 0; index < load(leaf + 0x64); ++index) {
        const uint32_t triangle = load(leaf + 0x60) + index * 8;
        const uint32_t flags = load(triangle + 4);
        store(frame + 0x38, triangle);   // 0x0001656D: before the mask test
        if (flags & load(query) & 0xFFFF) {
            const uint32_t packed = load(triangle);
            const uint32_t indices[3] = {packed & 0x3FF, (packed >> 10) & 0x3FF, (packed >> 20) & 0x3FF};
            // 0x00016587..0x000165EB, in the original's order (not the packed word's). Frame +0x48 is never written:
            // a selector of 3 would read it, which qualified() excludes.
            store(frame + 0x3C, indices[0]);
            store(frame + 0x44, indices[2]);
            store(frame + 0x50, (flags >> 20) & 3);
            store(frame + 0x54, (flags >> 22) & 3);
            store(frame + 0x5C, (flags >> 26) & 3);
            store(frame + 0x58, (flags >> 24) & 3);
            store(frame + 0x40, indices[1]);
            const uint32_t result = load(object + 0x48) + load(object + 0x38) * kTriangleRecordBytes;
            const uint32_t box = result + 0x2C;
            // The triangle's bounding box from the selected vertices. Five coordinates are copied as bits; the sixth
            // makes a real FLD/FSTP round trip through the frame (0x00016673..0x00016681), with its x87 flags. The
            // vertex buffer's address (+0x10A8) is reloaded for every coordinate, as the original does.
            for (unsigned i = 0; i < 5; ++i) {
                const uint32_t vertex = indices[(flags >> kBoxSelectorShifts[i]) & 3];
                store(
                    box + i * 4,
                    load(load(object + 0x10A8) + vertex * kVertexBytes + kBoxVertexCoordinates[i]));
            }
            const uint32_t last_vertex = indices[(flags >> kBoxSelectorShifts[5]) & 3];
            const double last = game::recomp::x87_f32(
                c, load(load(object + 0x10A8) + last_vertex * kVertexBytes + kBoxVertexCoordinates[5]));
            game::recomp::x87_store_f32(c, frame + 0x20, last);
            store(box + 20, load(frame + 0x20));
            if (overlap(c, box, query, false)) {
                if (!load(query + 0x20)) store(query + 0x20, result);   // the query's first
                // 0x00016700..0x0001677F: the nine coordinates as bits, in vertex order.
                for (unsigned v = 0; v < 3; ++v)
                    for (unsigned axis = 0; axis < 3; ++axis)
                        store(
                            result + v * 12 + axis * 4,
                            load(load(object + 0x10A8) + indices[v] * kVertexBytes + axis * 4));
                store(result + 0x24, load(triangle + 4) & 0xFFFF);   // the mask
                store(result + 0x28, load(triangle + 4) >> 28);      // the material
                store(result + 0x44, 0);
                store(query + 0x24, load(query + 0x24) + 1);
                store(object + 0x38, load(object + 0x38) + 1);
            }
        }
        store(frame + 0x2C, index + 1);   // 0x000167BA, rejected triangles included
    }
    // 0x000167A8..0x000167AC reload EBX on each mask-qualified triangle and otherwise leave it: the leaf either way.
    c.ebx = leaf;
}

void packed_triangles(Cpu& c) {
    // This loop calls no guest code and no helper, so a hook that is null on entry stays null: choose once, after the
    // last helper (0x001BAA50) has returned. x87_store_f32 keeps its own hook check (store_f32).
    if (game::recomp::g_write_hook)
        packed_triangles<true>(c);
    else
        packed_triangles<false>(c);
}

// The mesh hierarchy for one query, the first half of the query loop: for each node, each group whose box overlaps,
// each leaf whose box overlaps, transform the leaf's vertices and test its triangles. Locals live in the guest frame
// and are reloaded where the original reloads them.
void hierarchy(Cpu& c, const Bindings& binding) {
    const uint32_t frame = c.esp;
    c.eax = load32(c.esi + 0x10);
    write_word(frame + 0x1C, c.eax);
    while (c.eax) {
        c.ecx = load32(frame + 0x1C);
        c.eax = load32(c.ecx);
        write_word(frame + 0x34, c.edx);
        if (load32(c.eax + 4) > c.edx) {
            write_word(frame + 0x18, c.edx);
            bool more_groups;
            do {
                c.ebp = load32(c.eax);
                c.eax = load32(frame + 0x18);
                c.ebp += c.eax;
                write_word(frame + 0x28, c.ebp);
                if (overlap(c, c.ebp, c.edi, true)) {
                    c.edx = load32(c.ebp + 0x1C);
                    c.eax = 0;
                    write_word(frame + 0x30, 0);
                    if (c.edx) {
                        write_word(frame + 0x14, 0);
                        bool more_leaves;
                        do {
                            c.eax = load32(frame + 0x14);
                            c.ebx = load32(c.ebp + 0x18) + c.eax;
                            write_word(frame + 0x24, c.ebx);
                            if (overlap(c, c.ebx, c.edi, true)) {
                                // 0x00016523..0x00016547: push the matrix, load the leaf's (+0x18), transform its
                                // vertices into the object's buffer (descriptor +0x1098: source +0x58, count +0x5C),
                                // pop. Each call with the original's registers and return address.
                                binding.call(c, 0x1BA9C0, 0x16528);
                                c.ecx = c.ebx + 0x18;
                                binding.call(c, 0x1BA8F0, 0x16530);
                                c.eax = load32(c.ebx + 0x58);
                                write_word(c.esi + 0x109C, c.eax);
                                c.edx = load32(c.ebx + 0x5C);
                                c.ecx = c.esi + 0x1098;
                                binding.call(c, 0x1BABA0, 0x16547);
                                binding.call(c, 0x1BAA50, 0x1654C);
                                packed_triangles(c);
                            }
                            // 0x000167C4..0x000167E3: the leaf counter and cursor, from the frame; the count reloaded.
                            c.eax = load32(frame + 0x30);
                            c.edx = load32(frame + 0x14);
                            c.ecx = load32(c.ebp + 0x1C);
                            ++c.eax;
                            c.edx += kLeafBytes;
                            more_leaves = c.eax < c.ecx;
                            write_word(frame + 0x30, c.eax);
                            write_word(frame + 0x14, c.edx);
                        } while (more_leaves);
                        c.ecx = load32(frame + 0x1C);
                    }
                }
                c.edx = load32(frame + 0x34);
                c.ebp = load32(frame + 0x18);
                c.eax = load32(c.ecx);
                c.ebx = load32(c.eax + 4);
                ++c.edx;
                c.ebp += kGroupBytes;
                more_groups = c.edx < c.ebx;
                write_word(frame + 0x34, c.edx);
                write_word(frame + 0x18, c.ebp);
            } while (more_groups);
            c.edx = 0;
        }
        c.eax = load32(c.ecx + 4);
        write_word(frame + 0x1C, c.eax);
    }
}

// The CRT's _ftol after a floor or ceil call (0x0017C3E8), with its frame residue and FISTP rounding, as the
// translation of the original binds it (crt_ftol): not std::floor or an integer cast.
void convert_floor_result(Cpu& c, uint32_t ret) {
    game::recomp::crt_ftol(c.st0, c.esp, ret, c.ebp, c.x87_control, c.eax, c.ecx, c.edx);
}

// The grid for one query, the second half of the query loop from 0x00016819: the query box's cells (128 units each,
// wrapped modulo 32 in x and z), each cell's 8-byte bucket in each grid of the object's list, each bucket's objects
// whose box (+12) overlaps.
void grid(Cpu& c, const Bindings& binding) {
    using game::recomp::x87_f32;
    using game::recomp::x87_store_f64;
    // 0x00016819..0x00016871: floor(min x), floor(min z), ceil(max x), ceil(max z), each converted by _ftol. These
    // calls happen even when the query has no grid flag (0x4000).
    double argument = x87_f32(c, load32(c.edi + 8));
    c.esp -= 8;
    x87_store_f64(c, c.esp, argument);
    binding.call(c, 0x17C61D, 0x16827);
    convert_floor_result(c, 0x1682C);
    argument = x87_f32(c, load32(c.edi + 16));
    x87_store_f64(c, c.esp, argument);
    c.ebp = c.eax;
    binding.call(c, 0x17C61D, 0x16839);
    convert_floor_result(c, 0x1683E);
    argument = x87_f32(c, load32(c.edi + 20));
    x87_store_f64(c, c.esp, argument);
    c.ebx = c.eax;
    binding.call(c, 0x17C54F, 0x1684B);
    convert_floor_result(c, 0x16850);
    argument = x87_f32(c, load32(c.edi + 28));
    c.eax = uint32_t(int32_t(c.eax) >> 7);   // SAR 7: arithmetic, the cell of a negative coordinate
    x87_store_f64(c, c.esp, argument);
    c.ebp = uint32_t(int32_t(c.ebp) >> 7);
    write_word(c.esp + 0x24, c.ebp);
    write_word(c.esp + 0x34, c.eax);
    binding.call(c, 0x17C54F, 0x16869);
    c.esp += 8;
    convert_floor_result(c, 0x16871);
    c.edx = uint32_t(int32_t(c.eax) >> 7);
    c.eax = load32(c.edi);
    write_word(c.esp + 0x20, c.edx);
    if (!(c.eax & 0x4000)) return;
    c.ebx = uint32_t(int32_t(c.ebx) >> 7);
    c.ecx = c.ebx;
    write_word(c.esp + 0x28, c.ecx);
    if (int32_t(c.ecx) > int32_t(c.edx)) return;
    bool more_rows;
    do {
        c.ebx = c.ebp;
        write_word(c.esp + 0x30, c.ebx);
        if (int32_t(c.ebp) <= int32_t(load32(c.esp + 0x2C))) {
            // 0x000168A6..0x000168AD: the row (z modulo 32) times 32, then the column (x modulo 32).
            c.ecx = (c.ecx & 31) << 5;
            write_word(c.esp + 0x24, c.ecx);
            bool more_columns;
            do {
                c.ebp = load32(c.esi + 0x14);
                c.eax = (c.ebx & 31) + c.ecx;
                write_word(c.esp + 0x34, c.ebp);
                if (c.ebp) {
                    c.edx = c.eax * 8;
                    write_word(c.esp + 0x38, c.edx);
                    do {
                        c.eax = load32(c.ebp);
                        c.edx = load32(c.eax);
                        c.ebx = load32(c.esp + 0x38);
                        c.eax = load32(c.edx + c.ebx);
                        c.edx += c.ebx;
                        if (c.eax) {
                            c.eax = load32(c.edx + 4);
                            c.ebx = 0;
                            if (c.eax) {
                                do {
                                    c.ecx = load32(load32(c.edx) + c.ebx * 4);
                                    if (overlap(c, c.ecx + 12, c.edi, true)) {
                                        // Append the object to the list at +0x4C, counted at +0x3C; the query keeps
                                        // its first (+0x28) and its count (+0x2C).
                                        c.ebp = load32(c.esi + 0x4C);
                                        c.eax = c.ebp + load32(c.esi + 0x3C) * 4;
                                        c.ebp = load32(c.edi + 0x28);
                                        if (!c.ebp) write_word(c.edi + 0x28, c.eax);
                                        c.ebp = load32(c.esp + 0x34);
                                        write_word(c.eax, c.ecx);
                                        write_word(c.edi + 0x2C, load32(c.edi + 0x2C) + 1);
                                        write_word(c.esi + 0x3C, load32(c.esi + 0x3C) + 1);
                                    }
                                    c.eax = load32(c.edx + 4);
                                    ++c.ebx;
                                } while (c.ebx < c.eax);
                                c.ecx = load32(c.esp + 0x24);
                            }
                        }
                        c.ebp = load32(c.ebp + 4);
                        write_word(c.esp + 0x34, c.ebp);
                    } while (c.ebp);
                    c.edx = load32(c.esp + 0x20);
                    c.ebx = load32(c.esp + 0x30);
                }
                c.eax = load32(c.esp + 0x2C);
                ++c.ebx;
                write_word(c.esp + 0x30, c.ebx);
                more_columns = int32_t(c.ebx) <= int32_t(c.eax);
            } while (more_columns);
            c.ebp = load32(c.esp + 0x1C);
            c.ecx = load32(c.esp + 0x28);
        }
        ++c.ecx;
        write_word(c.esp + 0x28, c.ecx);
        more_rows = int32_t(c.ecx) <= int32_t(c.edx);
    } while (more_rows);
}

}  // namespace

bool run(Cpu& c, const Bindings& binding) {
    // Spec M25-D1: the body reads the matrix stack's cell pointer (0x00264C04) itself, which is the game thread's; on the
    // split worker the translation runs instead, whose matrix calls reach the worker's own stack (matrix::stack_global).
    if (!qualified(c, binding.guest_bytes) || xmem::thread_tag() == xmem::kSplitWorkerTag) {
        binding.original(c);
        return false;
    }
    // 0x000163D0..0x000163E9: PUSH EBP; MOV EBP,ESP; AND ESP,-8; SUB ESP,50; then EBX, EBP, ESI, EDI. Every byte of
    // the saves and the alignment is guest-visible.
    c.esp -= 4;
    write_word(c.esp, c.ebp);
    c.ebp = c.esp;
    c.esp = (c.esp & ~7u) - 0x50;
    c.esp -= 4;
    write_word(c.esp, c.ebx);
    c.esp -= 4;
    write_word(c.esp, c.ebp);
    c.esp -= 4;
    write_word(c.esp, c.esi);
    c.esi = c.ecx;
    c.edx = 0;
    c.esp -= 4;
    write_word(c.esp, c.edi);
    c.edi = load32(c.esi + 0x1C);
    write_word(c.esi + 0x38, 0);   // the triangle and object counts
    write_word(c.esi + 0x3C, 0);
    while (c.edi) {
        hierarchy(c, binding);
        grid(c, binding);
        c.edi = load32(c.edi + 0x40);
        if (c.edi) c.edx = 0;   // 0x000163F4: cleared again only for the queries after the first
    }
    // 0x000169BB..0x000169C2: restore and RET 0, which pops only the return address.
    c.edi = load32(c.esp);
    c.esp += 4;
    c.esi = load32(c.esp);
    c.esp += 4;
    c.ebp = load32(c.esp);
    c.esp += 4;
    c.ebx = load32(c.esp);
    c.esp = c.ebp;
    c.ebp = load32(c.esp);
    c.esp += 8;
    c.returns_float = 0;
    return true;
}

}  // namespace native::collision_gather
