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

struct ReverseClass {
    uint32_t vtable;        // the copied class's vtable (SnapshotClass::vtable); 0: the class is drawn live, nothing to merge
    uint32_t update;        // the vtable's +4, called by the update walk
    uint32_t late_update;   // the vtable's +8, called by the late walks
    uint32_t draw_pass;     // the pass whose draw writes the words the two methods read
};

constexpr ReverseClass kReverseClasses[] = {
    {0x001CDAE0, 0x000BDBA0, 0x000BDE30, 0x100},   // H: the flags +0x98, +0x9C (spec M19-D10)
    {0x001CD730, 0x000AE290, 0x000AE430, 0x10},    // G: +0xE0 and +0xE4 (both methods compare them), +0x184, +0x188 (spec M19-D13)
    {0x001CA678, 0x00043370, 0x000433C0, 0x8},     // X: each record's +0x1C (both methods load it); its draw runs in passes 0x4 and 0x8 (spec M19-D13)
    {0, 0x000B1290, 0x000B12D0, 0x8},              // E: records its draw writes live (spec M19-D10)
    // W (vtable 0x001CD7B0, 0x20C bytes, created by 0x000B9E70 with the task flags 0x00200100, so drawn in pass 0x100), drawn live: its draw
    // (0x000AFD40) raises +0xC0 (0x000AFD6F) and, when the draw goes on, +0xC4 (0x000AFE96); its update (0x000AF860) sees both and sets up the
    // list its late update (0x000AFA90) follows from +0x1A0 or +0x1DC (0x000AFA31 to 0x000AFA87, 0x000AFAC7 to 0x000AFAE0), a field nothing in
    // the class writes. The flags came up between the update and the late update, the late update followed the heap's old bytes
    // (0x3900, a float) and the PC's stage route died there at tick ~22,600 (spec M19-D14).
    {0, 0x000AF860, 0x000AFA90, 0x100},
    // The 0x290 class (vtable 0x001CD7F8, created by 0x000B9E70 with the task flags 0x00200100 (0x000B9FFA), so drawn in pass 0x100), drawn
    // live (object_snapshot.h): its draw (0x000B06E0) stores +0x130 (0x000B0713), +0x230 (0x000B09BC) and +0x134 (0x000B09C9); its update
    // (0x000B0210) reads +0x130 (0x000B03FE) and stores +0x230 (0x000B02F3), which the draw reads (0x000B0808 to 0x000B0917); its late
    // update (0x000B0600) reads +0x130 (0x000B061D) and clears +0x130 and +0x134 (0x000B06C2, 0x000B06CC). Beside the draw the update read
    // the flag before the draw set it, and the late update could clear it before the draw set it, moving it a tick (spec M19-D16).
    {0, 0x000B0210, 0x000B0600, 0x100},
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
