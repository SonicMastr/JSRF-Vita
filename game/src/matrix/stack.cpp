// MMATRIX's stack functions (spec M9 §4): identity, load and store, push and pop, the translation row, transpose,
// and saving and restoring the whole stack. None of them computes: every value is copied as its bits, as the
// original's MOVAPS, MOVUPS and MOV do.
#include <cstring>
#include <utility>

#include "game/global.h"
#include "matrix/matrix.h"

namespace game::matrix {
namespace {

using xmem::GuestPtr;

constexpr Matrix kIdentity = {{{1.0f, 0.0f, 0.0f, 0.0f},
                               {0.0f, 1.0f, 0.0f, 0.0f},
                               {0.0f, 0.0f, 1.0f, 0.0f},
                               {0.0f, 0.0f, 0.0f, 1.0f}}};

// The cell that holds the current matrix's address: *(0x00264C04).
GuestPtr<Matrix>& current_cell() {
    return *global<GuestPtr<GuestPtr<Matrix>>>(kCurrentCellPointer);
}

// The tag 0x001BB750 writes and the results 0x001BB780 returns (COM's S_OK, E_FAIL and E_UNEXPECTED).
constexpr uint32_t kSavedTag = 0x00000200;
constexpr uint32_t kOk = 0x00000000;
constexpr uint32_t kFail = 0x80004005;
constexpr uint32_t kUnexpected = 0x8000FFFF;

}  // namespace

Matrix& current() {
    return *current_cell();
}

void load_identity() {
    current() = kIdentity;
}

// The original loads all four rows before it stores any (MOVUPS when `source` is not 16-byte aligned, MOVAPS when
// it is), so a source that overlaps the current matrix is copied as it was: memmove.
void load(const Matrix* source) {
    std::memmove(&current(), source, sizeof(Matrix));
}

void store(Matrix* destination) {
    std::memmove(destination, &current(), sizeof(Matrix));
}

Matrix* current_matrix() {
    return &current();
}

// MOV ECX,EAX; ADD ECX,0x40; MOV [EDX],ECX; then the four rows of the old slot are copied into the new one.
void push() {
    GuestPtr<Matrix>& cell = current_cell();
    const Matrix* from = cell.get();
    cell = GuestPtr<Matrix>::at(cell.address() + sizeof(Matrix));
    *cell = *from;
}

void push_identity() {
    GuestPtr<Matrix>& cell = current_cell();
    cell = GuestPtr<Matrix>::at(cell.address() + sizeof(Matrix));
    *cell = kIdentity;
}

void pop() {
    GuestPtr<Matrix>& cell = current_cell();
    cell = GuestPtr<Matrix>::at(cell.address() - sizeof(Matrix));
}

// Rows 0 to 2 become identity's; row 3 (the translation) is kept.
void reset_rotation() {
    std::memcpy(current().m, kIdentity.m, 3 * sizeof kIdentity.m[0]);
}

// The original moves x through the x87 (FLD and FSTP of a dword, exact for every float but a signalling NaN, M9-D6 g)
// and y and z through integer registers, reading all three before it writes any: memmove, as `out` may overlap.
void get_translation(Vector3* out) {
    std::memmove(out, current().m[3], sizeof(Vector3));
}

// A null `translation` zeroes x, y and z (the original stores ECX, which is then 0); w is left alone either way. The
// original reads all three values before it writes any, so `translation` may overlap row 3: memmove.
void set_translation(const Vector3* translation) {
    if (translation) {
        std::memmove(current().m[3], translation, sizeof(Vector3));
    } else {
        const Vector3 zero = {0.0f, 0.0f, 0.0f};
        std::memcpy(current().m[3], &zero, sizeof(Vector3));
    }
}

// Six swaps across the diagonal, in the original's order (each a pair of dword moves).
void transpose() {
    Matrix& m = current();
    std::swap(m.m[0][1], m.m[1][0]);
    std::swap(m.m[0][2], m.m[2][0]);
    std::swap(m.m[0][3], m.m[3][0]);
    std::swap(m.m[1][2], m.m[2][1]);
    std::swap(m.m[1][3], m.m[3][1]);
    std::swap(m.m[2][3], m.m[3][2]);
}

// Fills the 12 bytes at 0x00264BF8 and returns their address, which a caller later hands to restore_stack.
SavedStack* save_stack() {
    SavedStack& saved = global<SavedStack>(kSavedStack);
    saved.current_cell = global<xmem::GuestAddr>(kCurrentCellPointer);
    saved.tag = kSavedTag;
    saved.scratch = global<xmem::GuestAddr>(kScratchMatrix);
    return &saved;
}

// CMP WORD [EAX+2],0 first (E_UNEXPECTED), then CMP BYTE [EAX+1],2 (E_FAIL); byte 0 is not checked.
uint32_t restore_stack(const SavedStack* saved) {
    if ((saved->tag >> 16) != 0) return kUnexpected;
    if (((saved->tag >> 8) & 0xFF) != 2) return kFail;
    global<xmem::GuestAddr>(kCurrentCellPointer) = saved->current_cell;
    global<xmem::GuestAddr>(kScratchMatrix) = saved->scratch;
    return kOk;
}

}  // namespace game::matrix
