// jet2/port/game: the depth sort of the draw list (CActMan::sortDrawList) on a table of the keys.
//
// The game sorts a linked list of actions by m_dwZSort with four radix passes, and each pass follows the list through
// every action (about 400 in a street) to read its key and set its link: 0.6 ms a frame of waiting for memory. Here the
// keys are read once into a table, the table is sorted, and the links are written once.
//
// The order is the game's: from the greatest key to the least, equal keys as they stood in the list (each of its passes
// keeps the order within a bin and chains the bins from 255 down).
#pragma once

#include <stdint.h>
#include <string.h>

#include "walk_ahead.h"

struct Jet2DrawSort {
    static constexpr unsigned kMost = 2048;
    struct Item {
        uint32_t key;
        void * action;
    };
    Item items[2][kMost];
    const Item * order = items[0];   // the last sort's result, for the walk that draws it
    unsigned count = 0;

    // Sorts the list at `root`; `end` becomes the place of the link behind its last action, as InsertDrawSortList
    // leaves it. False, with nothing changed, if the list is too long for the table.
    template <class Action>
    bool sort(Action *& root, Action **& end) {
        uint16_t bins[4][256];
        memset(bins, 0, sizeof bins);
        unsigned size = 0;
        for (Action * action = root; action != nullptr; action = action->m_lpZSort) {
            if (size == kMost) return false;
            const uint32_t key = action->m_dwZSort;
            items[0][size++] = {key, action};
            for (unsigned byte = 0; byte < 4; byte++) bins[byte][key >> (byte * 8) & 0xff]++;
        }

        const Item * from = items[0];
        for (unsigned byte = 0; byte < 4 && size > 1; byte++) {
            uint16_t * bin = bins[byte];
            if (bin[from[0].key >> (byte * 8) & 0xff] == size) continue;   // all have this byte: the order stays
            unsigned place = 0;
            for (int value = 255; value >= 0; value--) {   // the count of each value becomes its first place
                const unsigned here = bin[value];
                bin[value] = static_cast<uint16_t>(place);
                place += here;
            }
            Item * to = items[from == items[0] ? 1 : 0];
            for (unsigned i = 0; i < size; i++) to[bin[from[i].key >> (byte * 8) & 0xff]++] = from[i];
            from = to;
        }

        end = &root;
        for (unsigned i = 0; i < size; i++) {
            Action * action = static_cast<Action *>(from[i].action);
            *end = action;
            end = &action->m_lpZSort;
        }
        *end = nullptr;
        order = from;
        count = size;
        return true;
    }

    // The walk that draws the sorted list is at `step`: asks for the action after the next one (its vtable and flags,
    // and the line of m_lpZSort). A hint only, so an order that is no longer the list's does no harm.
    void ask(unsigned step) const {
        if (step + 2 < count) jet2_ask<0, 64>(order[step + 2].action);
    }
};

inline Jet2DrawSort jet2_draw_sort;
