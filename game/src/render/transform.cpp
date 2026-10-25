// The transform functions of the render library (render.h): the matrix transpose, the transform copy and the
// transform setter. Disassembly 0x00154250-0x0015450E, and the two state forwarders 0x00154520 and 0x00154540.
#include "game/global.h"
#include "game/guest.h"
#include "render/render.h"

namespace game::render {

namespace {

void swap_cells(Matrix4* matrix, uint32_t first, uint32_t second) {
    const uint32_t a = matrix->cell[first];
    const uint32_t b = matrix->cell[second];
    matrix->cell[first] = b;
    matrix->cell[second] = a;
}

}  // namespace

// 0x00154250 (thiscall of the matrix in ECX, no stack arguments): the six pairs (1,4), (2,8), (3,12), (6,9), (7,13),
// (11,14) are swapped, in the order of the original's loads and stores (cell offsets 4/0x10, 8/0x20, 0xC/0x30,
// 0x18/0x24, 0x1C/0x34, 0x2C/0x38).
void transpose_matrix(Matrix4* matrix) {
    swap_cells(matrix, 1, 4);
    swap_cells(matrix, 2, 8);
    swap_cells(matrix, 3, 12);
    swap_cells(matrix, 6, 9);
    swap_cells(matrix, 7, 13);
    swap_cells(matrix, 11, 14);
}

namespace {

// True when the `out_bytes` at `out` and the `other_bytes` at `other` do not overlap.
bool apart(const void* out, uint32_t out_bytes, const void* other, uint32_t other_bytes) {
    const uintptr_t o = reinterpret_cast<uintptr_t>(out), p = reinterpret_cast<uintptr_t>(other);
    return o + out_bytes <= p || p + other_bytes <= o;
}

}  // namespace

// 0x00154360: ECX = self, and the stack argument is `out`. The original reads each of the sixteen cells through the
// chain MOV EDX,[EAX+0x64]; MOV EDX,[EDX]; MOV EDX,[EDX+4*i], storing it at out + 4*i, then calls 0x00154250 with
// ECX = out (the six swaps of transpose_matrix).
//
// Spec M22-R8: the two pointers are read once and the matrix is stored already transposed (out[4*c + r] = in[4*r + c],
// the same bytes the copy followed by the six swaps leaves). That is the original's result only when no store of the
// loop changes a later read. One thread runs the function and it calls nothing, so the only writes between the reads
// are the original's own stores to `out`, and they cannot change a later read when `out` overlaps neither pointer word
// ([self + 0x64], [link]) nor the 64 source bytes. That is checked here; otherwise (never seen: the one caller,
// 0x0014DBE6, passes the staging area 0x00264C60) the original's loop runs as it was written.
void copy_transposed_transform(xmem::GuestAddr self, Matrix4* out) {
    const uint32_t* link_word = xmem::host<uint32_t>(self + 0x64);
    const xmem::GuestAddr link = *link_word;
    const uint32_t* matrix_word = xmem::host<uint32_t>(link);
    const xmem::GuestAddr source = *matrix_word;
    const uint32_t* in = xmem::host<uint32_t>(source);
    if (apart(out, sizeof(Matrix4), link_word, 4) && apart(out, sizeof(Matrix4), matrix_word, 4) &&
        apart(out, sizeof(Matrix4), in, sizeof(Matrix4))) {
        uint32_t* cell = out->cell;
        for (uint32_t r = 0; r < 4; ++r) {
            cell[0 + r] = in[4 * r + 0];
            cell[4 + r] = in[4 * r + 1];
            cell[8 + r] = in[4 * r + 2];
            cell[12 + r] = in[4 * r + 3];
        }
        return;
    }
    for (uint32_t i = 0; i < 16; ++i) {
        const xmem::GuestAddr again = global<xmem::GuestAddr>(self + 0x64);
        const xmem::GuestAddr held = global<xmem::GuestAddr>(again);
        out->cell[i] = global<uint32_t>(held + 4 * i);
    }
    transpose_matrix(out);
}

// 0x00154420. The state is the second stack argument and the matrix the third; -1 and 0 are the two special values.
uint32_t set_transform(xmem::GuestAddr self, uint32_t state, xmem::GuestAddr matrix) {
    if (matrix == 0xFFFFFFFFu) {
        // 0x00154429-0x00154438: MOV ECX,[EAX+0x64]; MOV EDX,[ECX]: the matrix pointer the object holds.
        const xmem::GuestAddr link = global<xmem::GuestAddr>(self + 0x64);
        const xmem::GuestAddr held = global<xmem::GuestAddr>(link);
        guest::call_stdcall(xdk::kSetTransform, {state, held});
        return 0;
    }
    if (matrix == 0) {
        // 0x001544FD: the identity matrix.
        guest::call_stdcall(xdk::kSetTransform, {state, kIdentityMatrix});
        return 0;
    }
    if (state != 1) {
        guest::call_stdcall(xdk::kSetTransform, {state, matrix});
        return 0;
    }
    // 0x00154460-0x001544EC: state 1 (the view transform) is also kept in the sixteen dwords at 0x00264EF8.
    for (uint32_t i = 0; i < 16; ++i) {
        global<uint32_t>(kViewTransformCopy + 4 * i) = global<uint32_t>(matrix + 4 * i);
    }
    guest::call_stdcall(xdk::kSetTransform, {1, matrix});
    return 0;
}

// 0x00154520 and 0x00154540: MOV EAX,[ESP+4]; MOV ECX,[EAX]; MOV EDX,[ESP+8]; ADD EDX,bias; MOV [ESP+8],EDX;
// MOV [ESP+4],EAX; JMP [ECX+0x6C]. The three stack dwords stay where the caller put them, so the slot's RET 0xC
// returns to the caller: a stdcall call with the same three arguments.
uint32_t forward_state_plus_6(xmem::GuestAddr self, uint32_t number, uint32_t value) {
    return guest::call_stdcall(guest::virtual_target(self, 0x6C), {self, number + 6, value});
}

uint32_t forward_state_plus_2(xmem::GuestAddr self, uint32_t number, uint32_t value) {
    return guest::call_stdcall(guest::virtual_target(self, 0x6C), {self, number + 2, value});
}

}  // namespace game::render
