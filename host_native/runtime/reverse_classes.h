#pragma once
// Spec M19-D10, D12, D13: the classes whose update methods read words that their draw writes. In serial the update of tick N+1 sees the
// whole draw of tick N; beside the draw it would see the words half written (a class drawn live) or, for a class drawn on a copy, the
// words as they stood before the draw (the merge has not run). So the game thread waits, before the class's first update method of the
// tick, until the draw has begun a pass after the class's own (every one of the class's objects has been drawn by then), and for a
// copied class merges its copies into the live objects there.
#include <cstddef>
#include <cstdint>

namespace native {

// The draw walk's passes (flags masks) in the order 0x000110A0 runs them.
constexpr uint32_t kDrawPassOrder[] = {0x4, 0x8, 0x10, 0x20, 0x4000, 0x40, 0x80, 0x100, 0x200, 0x8000, 0x400, 0x800, 0x1000, 0x2000, 0x20000};

constexpr size_t kDrawPassCount = sizeof kDrawPassOrder / sizeof kDrawPassOrder[0];

// `pass`'s place in kDrawPassOrder, or kDrawPassCount for a mask that is not one of its passes.
constexpr size_t draw_pass_index(uint32_t pass) {
    for (size_t i = 0; i < kDrawPassCount; ++i)
        if (kDrawPassOrder[i] == pass) return i;
    return kDrawPassCount;
}

// The passes that run after `pass`.
constexpr uint32_t passes_after(uint32_t pass) {
    uint32_t mask = 0;
    bool later = false;
    for (uint32_t p : kDrawPassOrder) {
        if (later) mask |= p;
        if (p == pass) later = true;
    }
    return mask;
}

// Spec M19-D17: the classes of 0x000B9E70's map objects draw in two calls of one sorted pass (0x000110A0's two walks): the first walk's
// call computes only whether and how far the object is seen, with the matrix stack and 0x000B9B50 (the model's sphere through the
// current matrix and the device's +0x9C test, which reads the frustum globals the view's camera set), and stores five words of the
// object; the sorted walk's call renders. Those five words are all the update methods read of the draw, so the draw thread computes
// them at the start of each view's viewport pass (early_visibility.h), before the pass's other draws, and the gate opens there.
struct VisibilityCall {
    uint32_t draw;          // the class's draw method (the vtable's +0xC), whose slot early_visibility.h wraps; 0: none (the gate waits for the pass)
    uint32_t argument;      // its first walk's argument in draw_pass (the table at 0x001EB880): the call that only computes visibility
    uint32_t size;          // the object's bytes (the _malloc of its creation), copied for the check of the draw's own call
    uint32_t words[5];      // the words that call stores (every call of the draw stores the first, 1, when the region bit is set)
    bool late_waits;        // the late update rewrites what the pass's rendering call reads live: it still waits for the pass
    // The E class's draw has no call that only computes visibility: its one call (argument 1, pass 0x8) computes each record's and renders
    // it. For it the pre-walk computes the records' four words (`words`, record offsets; the fifth 0) natively, as that call does
    // (early_visibility.cpp), and the draw's own call is made as it comes.
    bool records = false;
    // The current matrix the call stores (0x001BA950: 16 floats) for its rendering call to load (0x001BA8F0): its offset, or 0.
    uint32_t matrix = 0;
};

struct ReverseClass {
    uint32_t vtable;        // the copied class's vtable (SnapshotClass::vtable); 0: the class is drawn live, nothing to merge
    uint32_t update;        // the vtable's +4, called by the update walk
    uint32_t late_update;   // the vtable's +8, called by the late walks
    uint32_t draw_pass;     // the pass whose draw writes the words the two methods read
    VisibilityCall visibility = {};   // spec M19-D17; none: the methods wait for a pass after draw_pass
};

constexpr ReverseClass kReverseClasses[] = {
    // H: the flags +0x98, +0x9C (spec M19-D10). The draw 0x000BDFD0: case 7 (0x000BE04D..) stores +0x98, +0x9C, +0x140, +0x144 (through
    // 0x000B9B50's second argument) and +0x10, and the current matrix into +0x100 (0x000BE128..0x000BE12E); case 8 renders the model at
    // +0xA0 under that matrix. The late update 0x000BDE30 reads the flags and the collision
    // records at +0x160, starts effects (task creations: joins) and clears the flags: nothing the rendering reads.
    {0x001CDAE0, 0x000BDBA0, 0x000BDE30, 0x100, {0x000BDFD0, 7, 0x1A0, {0x98, 0x9C, 0x140, 0x144, 0x10}, false, false, 0x100}},
    // G: +0xE0 and +0xE4 (both methods compare them), +0x184, +0x188 (spec M19-D13). The draw 0x000AE560: argument 2 stores +0xE0, +0xE4,
    // +0x184, +0x188 and +0x10 (0x000AE58C..0x000AE651); argument 3 renders the cloth at +0xF4 (0x00015F90). The update 0x000AE290 in its
    // running state reads the flags and adds a record to the tick's collision list (0x0022FCE8, which only the update reads). The late
    // update 0x000AE430 steps the cloth (0x00015520 on +0xF4: its points at [+0x84], which the rendering reads live), so it keeps the gate.
    {0x001CD730, 0x000AE290, 0x000AE430, 0x10, {0x000AE560, 2, 0x1D4, {0xE0, 0xE4, 0x184, 0x188, 0x10}, true}},
    {0x001CA678, 0x00043370, 0x000433C0, 0x8},     // X: each record's +0x1C (both methods load it); its draw runs in passes 0x4 and 0x8 (spec M19-D13)
    // E (vtable 0x001CD838, 0x4C bytes with 0x1E0-byte records at [+0x44], their count +0x48; created by 0x000B9E70 with the task flags
    // 0x00200008 (0x000BA3E1), so drawn in pass 0x8 with argument 1): records its draw writes (spec M19-D10). The draw 0x000B2D20's argument
    // 1 path, for each record that is in use ([r] != 0) with its region bit set (+0x6C, 0x0006AC10): +0x74 = 1 (0x000B2D72), and unless
    // +0x144 is 10 its sphere through the record's transform (+0xA8, +0xB4, +0xC0) into +0x138 and +0x13C (0x000B2E41..0x000B2E49), +0x78
    // = 1 for class 0 or 1 (0x000B2E6C), then the rendering. The update and late update dispatch on each record's type (the tables at
    // 0x00215D48 and 0x00215D54) and the late update clears +0x74, +0x78 and +0x7C. Copied with its records since M19-D17.
    {0x001CD838, 0x000B1290, 0x000B12D0, 0x8, {0x000B2D20, 1, 0x4C, {0x74, 0x78, 0x138, 0x13C, 0}, false, true}},
    // W (vtable 0x001CD7B0, 0x20C bytes, created by 0x000B9E70 with the task flags 0x00200100, so drawn in pass 0x100): its draw
    // (0x000AFD40) raises +0xC0 (0x000AFD6F) and, when the draw goes on, +0xC4 (0x000AFE96); its update (0x000AF860) sees both and sets up the
    // list its late update (0x000AFA90) follows from +0x1A0 or +0x1DC (0x000AFA31 to 0x000AFA87, 0x000AFAC7 to 0x000AFAE0), a field nothing in
    // the class writes. The flags came up between the update and the late update, the late update followed the heap's old bytes
    // (0x3900, a float) and the PC's stage route died there at tick ~22,600 (spec M19-D14). Since M19-D17 it is copied (object_snapshot.h):
    // its late update stores +0x4C (10) and +0xCC, which the rendering call (argument 8) reads. Argument 7 stores +0xC0, +0xC4, +0x184, +0x188
    // and +0x10, and the current matrix into +0x144 (0x000AFE65..0x000AFE6B).
    {0x001CD7B0, 0x000AF860, 0x000AFA90, 0x100, {0x000AFD40, 7, 0x20C, {0xC0, 0xC4, 0x184, 0x188, 0x10}, false, false, 0x144}},
    // The 0x290 class (vtable 0x001CD7F8, created by 0x000B9E70 with the task flags 0x00200100 (0x000B9FFA), so drawn in pass 0x100): its draw
    // (0x000B06E0) stores +0x130 (0x000B0713), +0x230 (0x000B09BC) and +0x134 (0x000B09C9); its update (0x000B0210) reads +0x130 (0x000B03FE)
    // and stores +0x230 (0x000B02F3), which the draw reads (0x000B0808 to 0x000B0917); its late update (0x000B0600) reads +0x130 (0x000B061D)
    // and clears +0x130 and +0x134 (0x000B06C2, 0x000B06CC). Beside the draw the update read the flag before the draw set it, and the late
    // update could clear it before the draw set it, moving it a tick (spec M19-D16). Since M19-D17 it is copied: the late update also stores
    // +0x190 and +0x194, the rendering call's argument and model index. Argument 7 stores +0x130, +0x134, +0x230, +0x234 and +0x10, and the
    // current matrix into +0x1F0 (0x000B0998..0x000B099E).
    {0x001CD7F8, 0x000B0210, 0x000B0600, 0x100, {0x000B06E0, 7, 0x290, {0x130, 0x134, 0x230, 0x234, 0x10}, false, false, 0x1F0}},
};
// Not here: the Y class (vtable 0x001CD518, the character's 0x240-byte child). Its draw (0x000A2960) writes +0x1AC, +0x1B0 and +0x1B4, a
// fade state kept for its next draw: every load of those three offsets in the translation is in the draw itself (0x000A29D7 to 0x000A3207)
// or the constructor (0x000A4FE3), none in its update (0x000A5070) or late update (0x000A28B0), so no update method reads what the draw
// writes and the merge at the tick boundary (before the next post copies it) is already exact (spec M19-D13).
constexpr size_t kReverseClassCount = sizeof kReverseClasses / sizeof kReverseClasses[0];

// The class an update or late update method belongs to, or kReverseClassCount. (The game reaches a method through more than one walk and
// through forwarding slots, so the gate is installed on the methods themselves: install_reverse_gates, draw_overlap.h.)
constexpr size_t reverse_class_of(uint32_t method) {
    for (size_t i = 0; i < kReverseClassCount; ++i)
        if (kReverseClasses[i].update == method || kReverseClasses[i].late_update == method) return i;
    return kReverseClassCount;
}

}  // namespace native
