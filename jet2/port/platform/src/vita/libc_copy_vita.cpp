// The C library's copy, fill and compare functions, defined by the program: a size of at most 64 bytes is copied here
// (small_copy.h says why), a larger one goes to the kernel library's function, as VitaSDK's own memcpy, memmove
// and memset send every size. memcmp is small_compare.h's for every size.
//
// The link takes the first definition of a name, and the port's objects come before the libraries (build/link.py),
// so these replace newlib's for the whole program, the game's code included.
//
// The compiler also calls the ARM run-time ABI's names for copies and fills it makes itself (a structure assigned,
// a local zeroed): __aeabi_memcpy and __aeabi_memmove with memcpy's arguments, __aeabi_memset with the size before
// the value, __aeabi_memclr with no value, each also as 4 and 8 for pointers known to be aligned so. They return
// nothing. newlib's __aeabi_memcpy only jumped to memcpy, and its __aeabi_memset was a loop of single words.
//
// No function here may call another of these names, itself least of all: tests/build/test_libc_copy_object.py
// compiles this file as the build does and looks at every call it makes.
#include <stddef.h>

#include <psp2/kernel/clib.h>

#include <jet2_platform.h>

#include "small_compare.h"
#include "small_copy.h"

namespace {

inline void* copy(void* to, const void* from, size_t bytes) {
    if (bytes <= jet2::kSmallCopyBytes) {
        jet2::small_copy(to, from, bytes);
        return to;
    }
    return sceClibMemcpy(to, from, bytes);
}

// A small copy reads every byte before it writes one, so it is a move already.
inline void* move(void* to, const void* from, size_t bytes) {
    if (bytes <= jet2::kSmallCopyBytes) {
        jet2::small_copy(to, from, bytes);
        return to;
    }
    return sceClibMemmove(to, from, bytes);
}

inline void* fill(void* to, int value, size_t bytes) {
    if (bytes <= jet2::kSmallCopyBytes) {
        jet2::small_fill(to, value, bytes);
        return to;
    }
    return sceClibMemset(to, value, bytes);
}

}  // namespace

extern "C" {

void* memcpy(void* to, const void* from, size_t bytes) { return copy(to, from, bytes); }
void* memmove(void* to, const void* from, size_t bytes) { return move(to, from, bytes); }
void* memset(void* to, int value, size_t bytes) { return fill(to, value, bytes); }
int memcmp(const void* a, const void* b, size_t bytes) { return jet2::small_compare(a, b, bytes); }

void __aeabi_memcpy(void* to, const void* from, size_t bytes) { copy(to, from, bytes); }
void __aeabi_memcpy4(void* to, const void* from, size_t bytes) { copy(to, from, bytes); }
void __aeabi_memcpy8(void* to, const void* from, size_t bytes) { copy(to, from, bytes); }

void __aeabi_memmove(void* to, const void* from, size_t bytes) { move(to, from, bytes); }
void __aeabi_memmove4(void* to, const void* from, size_t bytes) { move(to, from, bytes); }
void __aeabi_memmove8(void* to, const void* from, size_t bytes) { move(to, from, bytes); }

// The size comes before the value in these three.
void __aeabi_memset(void* to, size_t bytes, int value) { fill(to, value, bytes); }
void __aeabi_memset4(void* to, size_t bytes, int value) { fill(to, value, bytes); }
void __aeabi_memset8(void* to, size_t bytes, int value) { fill(to, value, bytes); }

void __aeabi_memclr(void* to, size_t bytes) { fill(to, 0, bytes); }
void __aeabi_memclr4(void* to, size_t bytes) { fill(to, 0, bytes); }
void __aeabi_memclr8(void* to, size_t bytes) { fill(to, 0, bytes); }

}  // extern "C"

namespace jet2 {

void log_copy_self_check() {
    log_line(small_copy_self_check() ? "platform: copy self-check passed"
                                     : "platform: CRITICAL: a small copy or fill disagrees with a byte loop");
    if (!small_compare_self_check()) log_line("platform: CRITICAL: memcmp disagrees with a byte loop");
}

}  // namespace jet2
