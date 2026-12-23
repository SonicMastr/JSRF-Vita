// Copies and fills of at most 64 bytes, made in the program.
//
// VitaSDK's memcpy, memmove and memset are each one jump to the kernel library's sceClibMemcpy, sceClibMemmove and
// sceClibMemset: a call from Thumb code goes through a veneer, then the import's stub, then into another module, and
// only there is the size looked at (the disassembly of the build of 2026-12-23: `memcpy: b.w
// __sceClibMemcpy_from_thumb`). The game and the device layer copy matrices, vectors and short records thousands of
// times a frame, and for those the way there costs more than the copy. vita/libc_copy_vita.cpp therefore defines the
// three functions for the program: a small size is copied here, a large one goes to the kernel library as before.
//
// A size class is copied as blocks from its two ends that overlap in the middle (17 to 32 bytes: the first 16 and
// the last 16), which needs no loop and no branch on the exact size. Every block is read before any is written, so
// the ranges may overlap, as with memmove.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace jet2 {

constexpr size_t kSmallCopyBytes = 64;

namespace copy_detail {

// 16, 8, 4 and 2 bytes at any address, each read or written as one value: aligned(1) lets the access be anywhere,
// may_alias lets the bytes be of any type. The 16 are one vector register (NEON's on the Vita), so a block that is
// read stays in a register until it is written; a structure of 16 bytes went through the stack with this compiler.
// (The same three attributes make the unaligned vector types of GCC's own intrinsics headers.)
typedef unsigned char Block16 __attribute__((vector_size(16), aligned(1), may_alias));
typedef uint64_t Block8 __attribute__((aligned(1), may_alias));
typedef uint32_t Block4 __attribute__((aligned(1), may_alias));
typedef uint16_t Block2 __attribute__((aligned(1), may_alias));

// These types are never template arguments: GCC drops a typedef's attributes there, and the access would be an
// aligned one again (on a PC that is a fault at an odd address).

}  // namespace copy_detail

// Copies the first and the last BLOCK of a range of one to two blocks, both read before either is written.
#define JET2_COPY_ENDS(BLOCK)                                                               \
    do {                                                                                    \
        const size_t last = bytes - sizeof(BLOCK);                                          \
        const BLOCK head = *reinterpret_cast<const BLOCK*>(from);                           \
        const BLOCK tail = *reinterpret_cast<const BLOCK*>(from + last);                    \
        *reinterpret_cast<BLOCK*>(to) = head;                                               \
        *reinterpret_cast<BLOCK*>(to + last) = tail;                                        \
    } while (0)

// Copies `bytes` (at most kSmallCopyBytes) from `from` to `to`. The ranges may overlap.
inline void small_copy(void* to_address, const void* from_address, size_t bytes) {
    using namespace copy_detail;
    unsigned char* to = static_cast<unsigned char*>(to_address);
    const unsigned char* from = static_cast<const unsigned char*>(from_address);
    if (bytes > 32) {   // 33 to 64: the first 32 and the last 32, all four blocks read first
        const Block16 a = *reinterpret_cast<const Block16*>(from);
        const Block16 b = *reinterpret_cast<const Block16*>(from + 16);
        const Block16 c = *reinterpret_cast<const Block16*>(from + bytes - 32);
        const Block16 d = *reinterpret_cast<const Block16*>(from + bytes - 16);
        *reinterpret_cast<Block16*>(to) = a;
        *reinterpret_cast<Block16*>(to + 16) = b;
        *reinterpret_cast<Block16*>(to + bytes - 32) = c;
        *reinterpret_cast<Block16*>(to + bytes - 16) = d;
    } else if (bytes > 16) {
        JET2_COPY_ENDS(Block16);
    } else if (bytes >= 8) {
        JET2_COPY_ENDS(Block8);
    } else if (bytes >= 4) {
        JET2_COPY_ENDS(Block4);
    } else if (bytes >= 2) {
        JET2_COPY_ENDS(Block2);
    } else if (bytes) {
        *to = *from;
    }
}

#undef JET2_COPY_ENDS

// Writes the low byte of `value` to `bytes` (at most kSmallCopyBytes) bytes at `to`, as memset does.
inline void small_fill(void* to_address, int value, size_t bytes) {
    using namespace copy_detail;
    unsigned char* to = static_cast<unsigned char*>(to_address);
    const unsigned char byte = static_cast<unsigned char>(value);
    const uint64_t pattern = byte * UINT64_C(0x0101010101010101);   // the byte in each of its eight
    if (bytes >= 16) {
        const Block16 block = {byte, byte, byte, byte, byte, byte, byte, byte,
                               byte, byte, byte, byte, byte, byte, byte, byte};
        *reinterpret_cast<Block16*>(to) = block;
        if (bytes > 32) {   // 33 to 64: the two inner blocks as well; they overlap the outer ones below 64
            *reinterpret_cast<Block16*>(to + 16) = block;
            *reinterpret_cast<Block16*>(to + bytes - 32) = block;
        }
        *reinterpret_cast<Block16*>(to + bytes - 16) = block;
    } else if (bytes >= 8) {   // below 16: the first and the last value of that width, which may overlap
        *reinterpret_cast<Block8*>(to) = pattern;
        *reinterpret_cast<Block8*>(to + bytes - 8) = pattern;
    } else if (bytes >= 4) {
        *reinterpret_cast<Block4*>(to) = static_cast<uint32_t>(pattern);
        *reinterpret_cast<Block4*>(to + bytes - 4) = static_cast<uint32_t>(pattern);
    } else if (bytes >= 2) {
        *reinterpret_cast<Block2*>(to) = static_cast<uint16_t>(pattern);
        *reinterpret_cast<Block2*>(to + bytes - 2) = static_cast<uint16_t>(pattern);
    } else if (bytes) {
        *to = byte;
    }
}

// Every size, alignment and overlap of the two functions against a byte loop. The Vita's instructions for them are
// run by no PC test, so a boot makes this check once and logs its result (vita/libc_copy_vita.cpp).
bool small_copy_self_check();

}  // namespace jet2
