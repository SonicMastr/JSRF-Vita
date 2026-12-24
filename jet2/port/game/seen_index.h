// jet2/port/game: the seen regions of the camera's region, found by that region (M44).
//
// Jet2's MarkSeen (JSRF/Files/StageBin.cpp) reads its whole table of 1596 entries at every UpdateVisibleRegions, to mark
// the few of the camera's region in its stage: 0.13 ms a frame at 99th Street (the m3316-street capture). Here the
// entries are chained once by the camera's region, the field the game's loop tests first, and only that chain is read.
// The marks are ORed into the bit set, so their order does not matter.
#pragma once

extern "C" int jet2_m44_seen_on(void);   // jet2/port/profile/m44_maths_switches.cpp

// seen: entries of {regions, listed, from, seen}; marks in visible the `seen` bit of each entry whose from, regions and
// listed are these. from is a byte of the table, so only the regions 0 to 255 have entries. The game's thread alone
// asks: the chains are made at its first call.
template <class Entry, unsigned N, class Word>
static inline void jet2_mark_seen(const Entry (&seen)[N], unsigned regions, unsigned listed, unsigned from,
                                  Word * visible) {
    static_assert(N < 32768, "the chains are shorts");
    static short first[256], next[N];
    static bool made;
    if (!made) {
        for (int r = 0; r < 256; r++) first[r] = -1;
        for (int k = (int)N - 1; k >= 0; k--) {
            next[k] = first[seen[k].from];
            first[seen[k].from] = (short)k;
        }
        made = true;
    }
    if (from > 255) return;
    for (int k = first[from]; k >= 0; k = next[k]) {
        if (seen[k].regions == regions && seen[k].listed == listed) {
            visible[seen[k].seen >> 5] |= 1u << (seen[k].seen & 0x1F);
        }
    }
}
