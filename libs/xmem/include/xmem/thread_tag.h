#pragma once
// A per-thread value read in one instruction (spec M19-D4, M25-D1). The overlapped draw thread and the split worker run
// decompiled code beside the game thread, and a few guest structures must exist once per thread there (the matrix stack,
// game/src/matrix; the math library's result dwords and the collision lists, game/src/split): the
// code that reaches them asks which thread it runs on, at every access, so the question must cost almost nothing.
//
// On the PS Vita the tag is TPIDRURW (CP15 c13, c0, 2): zero-initialized, saved and restored with each thread, and free
// for applications (SDK System guide, "Thread management"); no library jsrf-native links reads or writes it (facts note
// docs/superpowers/notes/2026-10-18-m18-game-thread-facts.md §10). Elsewhere it is a thread_local, which costs one
// segment-relative load on the PC. Every thread starts at 0.
#include <cstdint>

namespace xmem {

// The tag of the overlapped draw thread. 0: any other thread.
constexpr uint32_t kDrawThreadTag = 1;
// The game thread's tag while an overlapped draw job is open: it then reaches the matrix stack's copy
// (game/src/matrix/matrix.h), and the draw thread the real one.
constexpr uint32_t kMatrixCopyTag = 2;
// Spec M25-D1: the split worker, while it runs the second half of a run of update tasks (and the game thread itself
// for that half in deterministic mode). It reaches its own copy of the math and matrix libraries' globals
// (game/src/split/split.h), and host replacements refuse it.
constexpr uint32_t kSplitWorkerTag = 3;

#if defined(__vita__) && defined(__arm__) && defined(__GNUC__)
inline uint32_t thread_tag() {
    uint32_t tag;
    __asm__ volatile("mrc p15, 0, %0, c13, c0, 2" : "=r"(tag));   // read TPIDRURW
    return tag;
}
inline void set_thread_tag(uint32_t tag) {
    __asm__ volatile("mcr p15, 0, %0, c13, c0, 2" : : "r"(tag) : "memory");   // write TPIDRURW
}
#else
namespace detail {
inline thread_local uint32_t t_thread_tag = 0;
}
inline uint32_t thread_tag() {
    return detail::t_thread_tag;
}
inline void set_thread_tag(uint32_t tag) {
    detail::t_thread_tag = tag;
}
#endif

}  // namespace xmem
