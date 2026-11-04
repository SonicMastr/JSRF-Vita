// MMATRIX's stack functions (spec M9 §4): identity, load and store, push and pop, the translation row, transpose,
// saving and restoring the whole stack, and (spec M11 §4 item 10) creating and destroying it. None of them computes:
// every value is copied as its bits, as the original's MOVAPS, MOVUPS and MOV do.
#include <cstring>
#include <utility>

#include "game/global.h"
#include "matrix/matrix.h"
#include "split/split.h"
#include "xapi/virtual_memory.h"

namespace game::matrix {
namespace {

using xmem::GuestPtr;

constexpr Matrix kIdentity = {{{1.0f, 0.0f, 0.0f, 0.0f},
                               {0.0f, 1.0f, 0.0f, 0.0f},
                               {0.0f, 0.0f, 1.0f, 0.0f},
                               {0.0f, 0.0f, 0.0f, 1.0f}}};

// The cell that holds the current matrix's address: *(0x00264C04).
GuestPtr<Matrix>& current_cell() {
    return *stack_global<GuestPtr<GuestPtr<Matrix>>>(kCurrentCellPointer);
}

// The tag 0x001BB750 writes and the results 0x001BB780 returns (COM's S_OK, E_FAIL and E_UNEXPECTED).
constexpr uint32_t kSavedTag = 0x00000200;
constexpr uint32_t kOk = 0x00000000;
constexpr uint32_t kFail = 0x80004005;
constexpr uint32_t kUnexpected = 0x8000FFFF;
constexpr uint32_t kOutOfMemory = 0x8007000E;   // E_OUTOFMEMORY

}  // namespace

// Spec M25-D1: on the split worker the cells load_identity, push, push_identity and pop reach are noted for the merge
// (split.h).
void load_identity() {
    if (split::on_worker()) split::note_cell(current_cell().address());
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
    if (split::on_worker()) split::note_cell(cell.address());
    *cell = *from;
}

void push_identity() {
    GuestPtr<Matrix>& cell = current_cell();
    cell = GuestPtr<Matrix>::at(cell.address() + sizeof(Matrix));
    if (split::on_worker()) split::note_cell(cell.address());
    *cell = kIdentity;
}

void pop() {
    GuestPtr<Matrix>& cell = current_cell();
    cell = GuestPtr<Matrix>::at(cell.address() - sizeof(Matrix));
    if (split::on_worker()) split::note_cell(cell.address());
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

namespace {

// Spec M19-D4: the render library keeps a saved record's address and restores it later (0x00154DC0 saves; 0x00154D70
// and 0x00159F80 restore, and 0x00154D94 caches the record's current_cell in the device wrapper), possibly on the
// other thread. So a record saved on the copy's thread holds the real stack's addresses (its cell variable 0x00264C10
// and the matrices of the real block) in place of the copy's own, and restoring there maps them back: each thread
// restores onto its own stack, whichever saved the record, and the wrapper only ever caches the real cell variable.
// Addresses outside both stacks (a stack of some other block swapped in) are kept as they are. On any other thread both
// maps are identity.
constexpr uint32_t kBlockBytes = (((kGameStackDepth + 1) & ~1u) + 2) * sizeof(Matrix);   // create_stack's block

bool on_copy_thread() {
    return g_copy_stack_globals != 0 && xmem::thread_tag() == xmem::kMatrixCopyTag;
}

// The copy's address `own` as the real stack's equivalent.
xmem::GuestAddr to_game_stack(xmem::GuestAddr own) {
    if (!on_copy_thread()) return own;
    if (own == stack_global_address(kCurrentCell)) return kCurrentCell;
    const xmem::GuestAddr copy_block = stack_global<xmem::GuestAddr>(kStackBlock);
    const xmem::GuestAddr real_block = global<xmem::GuestAddr>(kStackBlock);
    if (own >= copy_block && own - copy_block < kBlockBytes) return real_block + (own - copy_block);
    return own;
}

// The real stack's address `saved` as the copy's equivalent.
xmem::GuestAddr to_own_stack(xmem::GuestAddr saved) {
    if (!on_copy_thread()) return saved;
    if (saved == kCurrentCell) return stack_global_address(kCurrentCell);
    const xmem::GuestAddr copy_block = stack_global<xmem::GuestAddr>(kStackBlock);
    const xmem::GuestAddr real_block = global<xmem::GuestAddr>(kStackBlock);
    if (saved >= real_block && saved - real_block < kBlockBytes) return copy_block + (saved - real_block);
    return saved;
}

}  // namespace

// Fills the 12 bytes at 0x00264BF8 and returns their address, which a caller later hands to restore_stack.
SavedStack* save_stack() {
    split::refuse_on_worker("matrix::save_stack (0x001BB750)");
    SavedStack& saved = stack_global<SavedStack>(kSavedStack);
    saved.current_cell = to_game_stack(stack_global<xmem::GuestAddr>(kCurrentCellPointer));
    saved.tag = kSavedTag;
    saved.scratch = to_game_stack(stack_global<xmem::GuestAddr>(kScratchMatrix));
    return &saved;
}

// CMP WORD [EAX+2],0 first (E_UNEXPECTED), then CMP BYTE [EAX+1],2 (E_FAIL); byte 0 is not checked.
uint32_t restore_stack(const SavedStack* saved) {
    split::refuse_on_worker("matrix::restore_stack (0x001BB780)");
    if ((saved->tag >> 16) != 0) return kUnexpected;
    if (((saved->tag >> 8) & 0xFF) != 2) return kFail;
    stack_global<xmem::GuestAddr>(kCurrentCellPointer) = to_own_stack(saved->current_cell);
    stack_global<xmem::GuestAddr>(kScratchMatrix) = to_own_stack(saved->scratch);
    return kOk;
}

// 0x001BB690. The depth is rounded up to even (INC; AND ~1), and the block holds two matrices more: the scratch matrix
// and a spare one, then the stack, whose matrices start as identity (REP STOSD of zeros, then 1.0 at +0x00, +0x14,
// +0x28 and +0x3C). The sizes wrap as the original's 32-bit arithmetic does. The globals change only on success.
uint32_t create_stack(uint32_t depth) {
    split::refuse_on_worker("matrix::create_stack (0x001BB690)");
    const uint32_t matrices = (depth + 1) & ~1u;
    const xmem::GuestAddr block = xapi::virtual_alloc(0, (matrices + 2) << 6, xapi::kMemCommit | xapi::kMemReserve,
                                                      xapi::kPageReadWrite);
    if (block == 0) return kOutOfMemory;
    const xmem::GuestAddr first = block + 2 * sizeof(Matrix);
    for (uint32_t i = 0; i < matrices; ++i) *xmem::host<Matrix>(first + i * sizeof(Matrix)) = kIdentity;
    stack_global<xmem::GuestAddr>(kStackBlock) = block;
    stack_global<xmem::GuestAddr>(kCurrentCell) = first;
    stack_global<xmem::GuestAddr>(kScratchMatrix) = block;
    stack_global<xmem::GuestAddr>(kCurrentCellPointer) = kCurrentCell;
    return kOk;
}

// 0x001BB720: VirtualFree(block, 0, MEM_RELEASE) when there is a block, then the block, the scratch matrix and the
// current-cell pointer are cleared (the current cell is not). EAX is VirtualFree's result, or the 0 just read.
uint32_t destroy_stack() {
    split::refuse_on_worker("matrix::destroy_stack (0x001BB720)");
    uint32_t result = 0;
    const xmem::GuestAddr block = stack_global<xmem::GuestAddr>(kStackBlock);
    if (block != 0) {
        result = xapi::virtual_free(block, 0, xapi::kMemRelease);
        stack_global<xmem::GuestAddr>(kStackBlock) = 0;
    }
    stack_global<xmem::GuestAddr>(kScratchMatrix) = 0;
    stack_global<xmem::GuestAddr>(kCurrentCellPointer) = 0;
    return result;
}

void init_thread_stack(xmem::GuestAddr globals, xmem::GuestAddr block, uint32_t depth) {
    const uint32_t matrices = (depth + 1) & ~1u;   // create_stack's rounding
    const xmem::GuestAddr first = block + 2 * sizeof(Matrix);
    for (uint32_t i = 0; i < matrices; ++i) *xmem::host<Matrix>(first + i * sizeof(Matrix)) = kIdentity;
    const auto at = [globals](xmem::GuestAddr original) { return globals + (original - kStackGlobalsBegin); };
    *xmem::host<SavedStack>(at(kSavedStack)) = SavedStack{};
    *xmem::host<xmem::GuestAddr>(at(kStackBlock)) = block;
    *xmem::host<xmem::GuestAddr>(at(kCurrentCell)) = first;
    *xmem::host<xmem::GuestAddr>(at(kScratchMatrix)) = block;
    *xmem::host<xmem::GuestAddr>(at(kCurrentCellPointer)) = at(kCurrentCell);
}

bool copy_thread_stack(xmem::GuestAddr from, xmem::GuestAddr to, uint32_t to_depth) {
    const auto at = [](xmem::GuestAddr globals, xmem::GuestAddr original) {
        return globals + (original - kStackGlobalsBegin);
    };
    const auto word = [](xmem::GuestAddr address) -> xmem::GuestAddr& { return *xmem::host<xmem::GuestAddr>(address); };
    if (word(at(from, kCurrentCellPointer)) != at(from, kCurrentCell)) return false;
    const xmem::GuestAddr from_first = word(at(from, kStackBlock)) + 2 * sizeof(Matrix);
    const xmem::GuestAddr from_cell = word(at(from, kCurrentCell));
    if (from_cell < from_first || (from_cell - from_first) % sizeof(Matrix) != 0) return false;
    const uint32_t depth = (from_cell - from_first) / sizeof(Matrix);
    if (depth >= ((to_depth + 1) & ~1u)) return false;   // init_thread_stack's matrix count
    const xmem::GuestAddr to_first = word(at(to, kStackBlock)) + 2 * sizeof(Matrix);
    std::memcpy(xmem::host<Matrix>(to_first), xmem::host<const Matrix>(from_first), (depth + 1) * sizeof(Matrix));
    const xmem::GuestAddr from_scratch = word(at(from, kScratchMatrix));
    const xmem::GuestAddr to_scratch = word(at(to, kScratchMatrix));
    std::memcpy(xmem::host<Matrix>(to_scratch), xmem::host<const Matrix>(from_scratch), sizeof(Matrix));
    word(at(to, kCurrentCell)) = to_first + depth * sizeof(Matrix);
    return true;
}

}  // namespace game::matrix
