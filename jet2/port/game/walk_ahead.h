// jet2/port/game: "ask ahead" for the game's list walks.
//
// The game thread spends much of a crowded frame waiting for memory in walks over lists of objects: each step loads
// the next pointer out of an object that is in neither cache. The Cortex-A9 can have several line fills on the way at
// once (32-byte lines), but a walk that only learns an address when the one before it arrives has one at a time.
//
// The lists change seldom. So a walk remembers the objects its last pass met, in order, and at each step asks the
// cache (PLD) for the lines it will read of the object it met `Ahead` steps later that time. The memory is only a
// hint: an object that left the list, or was freed, costs one useless ask (PLD never faults), and nothing the walk
// does depends on it.
//
// Sizes: a Trail holds the last pass of a list of up to Size objects (a longer list wraps, and the hints are lost);
// each step is one load and one store in order.
#pragma once

#include <stdint.h>

#ifndef JET2_ASK
#define JET2_ASK(address) __builtin_prefetch(address)
#endif

// Lines: the offsets of the object that the walk reads, one ask for each (offsets in the ELF, not guessed).
template <unsigned Size, unsigned Ahead, unsigned... Lines>
struct Jet2Trail {
    static_assert(Size != 0 && (Size & (Size - 1)) == 0, "Size is a power of two");
    const char * seen[Size];   // zero at the start (static storage): nothing is asked for yet

    // `step`: the object's place in the pass, from 0.
    __attribute__((always_inline)) void meet(unsigned step, const void * object) {
        const char * next = seen[(step + Ahead) & (Size - 1)];
        seen[step & (Size - 1)] = static_cast<const char *>(object);
        if (next != nullptr) {
            (JET2_ASK(next + Lines), ...);
        }
    }
};

// A walk that recurses (the action tree): one count through the whole recursion, restarted by the call for the root.
template <class Trail>
struct Jet2TreeWalk {
    Trail trail;
    unsigned step;

    void start() { step = 0; }
    __attribute__((always_inline)) void meet(const void * object) { trail.meet(step++, object); }
};

// Lines of one object, asked as soon as its address is known: a tree node's child and sibling, or an element of an
// array some places ahead.
template <unsigned... Lines>
__attribute__((always_inline)) inline void jet2_ask(const void * object) {
    if (object != nullptr) {
        (JET2_ASK(static_cast<const char *>(object) + Lines), ...);
    }
}

// The walks that use it, with the offsets each reads.
// CActBase (Action.hpp): vtable 0, m_ActFlag 4, m_dwDrawChildMask 12, m_lpChild 40, m_lpSiblingNext 48,
// m_lpDrawNext 52. The draw list is walked once a camera, into draw_table.h's table. A class's own fields begin at 68,
// so its step usually reads the line of 76 first.
inline Jet2Trail<2048, 6, 4, 12, 52> jet2_draw_walk;
inline Jet2TreeWalk<Jet2Trail<2048, 4, 4, 48, 76>> jet2_exec0_walk;
inline Jet2TreeWalk<Jet2Trail<2048, 4, 4, 48, 76>> jet2_exec1_walk;
// CStageChildObject: the last field its steps read, parent (512). The root of the tree restarts these too.
inline Jet2TreeWalk<Jet2Trail<1024, 2, 512>> jet2_child0_walk;
inline Jet2TreeWalk<Jet2Trail<1024, 2, 512>> jet2_child1_walk;
