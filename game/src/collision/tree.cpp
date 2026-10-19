// The collision tree (collision.h): the walk 0x0001D940 -> 0x0001D7B0, the point-set move 0x0001B3A0 and the box helpers
// 0x00017CC0, 0x00017A50 and 0x00017BC0 (plan M18 T6.1). Each field is read when the original reads it, after the
// writes before it, so records that overlap behave as they do in the original.
#include <cstddef>
#include <cstring>

#include "collision/collision.h"
#include "math/math.h"
#include "matrix/matrix.h"

namespace game::collision {

namespace {

// Copies a point's three dwords into `to`, each read just before it is written (MOV reg,[src]; MOV [dst],reg, as at
// 0x00017CED-0x00017CFC): the bits, so a NaN payload or a negative zero survives.
void copy_point_bits(Vector3* to, const Vector3* from) {
    uint32_t dword;
    std::memcpy(&dword, &from->x, 4);
    std::memcpy(&to->x, &dword, 4);
    std::memcpy(&dword, &from->y, 4);
    std::memcpy(&to->y, &dword, 4);
    std::memcpy(&dword, &from->z, 4);
    std::memcpy(&to->z, &dword, 4);
}

// The first point into both corners: the smaller corner, then the larger.
void start_box(Box* box, const Vector3* first) {
    copy_point_bits(&box->min, first);
    copy_point_bits(&box->max, first);
}

// Grows the box by one point, in the original's order (0x00017D20-0x00017D77, the same in 0x00017A50 and 0x00017BC0):
// for x, then y, then z, the smaller corner by min_float(corner, point) and the larger by max_float(corner, point),
// each result stored (FSTP dword) before the next pair is read. The operand order decides ties and NaNs.
void grow_box(Box* box, const Vector3* p) {
    box->min.x = math::min_float(box->min.x, p->x);
    box->max.x = math::max_float(box->max.x, p->x);
    box->min.y = math::min_float(box->min.y, p->y);
    box->max.y = math::max_float(box->max.y, p->y);
    box->min.z = math::min_float(box->min.z, p->z);
    box->max.z = math::max_float(box->max.z, p->z);
}

// A guest address as the pointer a decompiled callee takes: null for 0, as the original's tests of the register see it.
Vector3* point_at(xmem::GuestAddr address) {
    return address == 0 ? nullptr : xmem::host<Vector3>(address);
}

// The buffer the set's index selects: MOV ECX,[ESI+ECX*4+0x20] with the whole index, read where the original reads it
// (the index is 0 or 1 after the flip, unless a moved point overwrote it).
xmem::GuestAddr selected_buffer(const PointSet* set) {
    return *xmem::host<xmem::GuestAddr>(xmem::guest(set) + uint32_t(offsetof(PointSet, buffers)) + 4 * set->buffer_index);
}

}  // namespace

// 0x00017CC7-0x00017CDF: TEST ESI,ESI; TEST EAX,EAX; TEST ECX,ECX with JE/JE/JBE to the RET. Then CMP ECX,1 and, after
// the copies (which leave the flags alone), JBE past the loop; the loop runs count - 1 times (DEC EBP; JNE).
void box_of_points(Box* box, const Vector3* points, uint32_t count) {
    if (box == nullptr || points == nullptr || count == 0) return;
    start_box(box, points);
    for (uint32_t i = 1; i < count; ++i) grow_box(box, points + i);
}

// 0x00017A50: the copies of `a` (0x00017A5B-0x00017A85), then one growth by `b`.
void box_of_two_points(Box* box, const Vector3* a, const Vector3* b) {
    start_box(box, a);
    grow_box(box, b);
}

// 0x00017BC0: the copies of `a`, then the growths by `b` (EBX, 0x00017BC5) and by `c` (the fourth argument, loaded at
// 0x00017C52).
void box_of_three_points(Box* box, const Vector3* a, const Vector3* b, const Vector3* c) {
    start_box(box, a);
    grow_box(box, b);
    grow_box(box, c);
}

// 0x0001B3A0. MOV EAX,[ESI+0x18]; DEC EAX; AND EAX,1: the new index. The loop (0x0001B3C3-0x0001B3DF) re-reads the
// index, the source and the selected buffer at each point, and the count at each test, so this one does too; the
// offset is a 32-bit sum (ADD EDX,EDI; ADD ECX,EDI). Each point goes through 0x001BAB20 (fastcall: ECX out, EDX in),
// which copies the matrix's translation for a null input. Then 0x00017CC0(set, selected buffer, count), with the count
// read before the index (0x0001B3E2).
void move_point_set(PointSet* set) {
    if (set == nullptr) return;
    set->buffer_index = (set->buffer_index - 1) & 1;
    for (uint32_t i = 0; i < set->count; ++i) {
        const uint32_t offset = 12 * i;
        const xmem::GuestAddr source = set->source.address() + offset;
        const xmem::GuestAddr out = selected_buffer(set) + offset;
        matrix::transform_point(xmem::host<Vector3>(out), point_at(source));
    }
    const uint32_t count = set->count;
    box_of_points(&set->box, point_at(selected_buffer(set)), count);
}

// 0x0001D7B0: for each node from `node` along next_sibling (+0x2C, read after the pop): PUSH (0x001BA9C0), translate_by
// the node (0x001BAAA0, ECX = node), rotate_xyz its angles (0x001BAC50, ECX = node + 0x0C; the EDX it zeroes is never
// read), scale_by its scale (0x001BB270), 0x0001B3A0 on its point set (+0x24), itself on the first child (+0x28, read
// after the move), POP (0x001BAA50). The recursion is a C++ call, as the original's is a CALL.
void move_tree(TreeNode* node) {
    while (node != nullptr) {
        matrix::push();
        matrix::translate_by(&node->translation);
        matrix::rotate_xyz(node->angles);
        matrix::scale_by(&node->scale);
        move_point_set(node->points.get());
        move_tree(node->first_child.get());
        matrix::pop();
        node = node->next_sibling.get();
    }
}

// 0x0001D940: MOV EAX,[ESP+4]; MOV EDX,[EAX]; MOV [ESP+4],EDX; JMP 0x0001D7B0. The decompiled form leaves the caller's
// argument slot as it was, which 0x0001D7B0's RET 4 pops in both: no caller reads it after the call.
void move_tree_at(const Tree* tree) {
    move_tree(tree->root.get());
}

}  // namespace game::collision
