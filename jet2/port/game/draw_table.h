// jet2/port/game: the draw list's flags in one table for the draw passes of a camera.
//
// CActMan::drawMany walks the whole draw list in each of its 14 passes, and a pass takes only the few actions whose
// m_ActFlag has its bit. The list goes through every action of the stage, scattered over the memory, so most of the
// passes' time went into waiting for the flags of actions they skip (2.1 ms a frame in the Dogenzaka market). Here the
// list is walked once a camera, and the passes look through a table of the flags: 12 bytes an action, in order.
//
// Why a pass still meets the same actions in the same order:
// - The list changes only in CActMan::InsertDrawList and DeleteDrawList. Both say so (`changed`), and a walk that is
//   under way goes on along the list itself from the action it is at, as the game's loop would. The next pass of the
//   camera fills the table again (without that, walks along the list were a quarter of drawManyDefault's samples in
//   the market).
// - The game's own test of the flags stays in the loop, on the action itself. So a flag taken away between the passes
//   counts at once. One added there counts from the next filling on: only the constructors, the update and
//   CProgress::Show add any, and none of them runs from a draw function.
#pragma once

#include <stdint.h>

#include "walk_ahead.h"

struct Jet2DrawTable {
    static constexpr unsigned kMost = 2048;   // a longer list is walked as the game does
    struct Entry {
        void * action;
        uint32_t flags;
        uint32_t cameras;   // m_dwDrawChildMask
    };
    Entry entries[kMost];
    unsigned count;
    const void * head;     // the first action of the list in the table; null: no table
    unsigned generation;   // steps with every change: a walk knows by it that its table is gone
    bool passes;           // inside the passes of a camera: a pass that finds no table fills it
    unsigned used;         // walks that took the table (the test asks)

    // The list, or what is in the table, is no longer what it was.
    void changed() {
        head = nullptr;
        generation++;
    }

    template <class Action>
    void fill(Action * first) {
        changed();
        count = 0;
        for (Action * action = first; action != nullptr; action = action->m_lpDrawNext) {
            if (count == kMost) {
                passes = false;   // this camera's passes walk the list
                return;
            }
            jet2_draw_walk.meet(count, action);
            entries[count++] = {action, static_cast<uint32_t>(action->m_ActFlag),
                                static_cast<uint32_t>(action->m_dwDrawChildMask)};
        }
        head = first;
    }
};

inline Jet2DrawTable jet2_draw_table;

// Around the passes of one camera (CActMan::drawMany).
struct Jet2DrawTableScope {
    template <class Action>
    explicit Jet2DrawTableScope(Action * first) : around_(jet2_draw_table.passes) {
        jet2_draw_table.passes = true;
        jet2_draw_table.fill(first);
    }
    ~Jet2DrawTableScope() {
        jet2_draw_table.changed();
        jet2_draw_table.passes = around_;
    }
    Jet2DrawTableScope(const Jet2DrawTableScope &) = delete;
    Jet2DrawTableScope & operator=(const Jet2DrawTableScope &) = delete;

private:
    bool around_;
};

// One pass: the actions it may take, from the table if there is one, else every action of the list. `any`, `cameras`
// and `all` are drawMany*'s flagFilterAny1, otherBitfieldFilterAny and flagFilterAll.
template <class Action>
class Jet2DrawWalk {
public:
    Jet2DrawWalk(uint32_t any, uint32_t cameras, uint32_t all) : any_(any), cameras_(cameras), all_(all) {}

    Action * first(Action * head) {
        if (jet2_draw_table.passes && jet2_draw_table.head != head) jet2_draw_table.fill(head);
        tabled_ = head != nullptr && jet2_draw_table.head == head;
        if (!tabled_) return head;
        jet2_draw_table.used++;
        generation_ = jet2_draw_table.generation;
        found_ = find(0);
        return take();
    }

    Action * next(Action * action) {
        if (!tabled_) return action->m_lpDrawNext;
        if (generation_ != jet2_draw_table.generation) {   // the list changed while this action was drawn
            tabled_ = false;
            return action->m_lpDrawNext;
        }
        return take();
    }

private:
    unsigned find(unsigned at) const {
        const Jet2DrawTable & table = jet2_draw_table;
        for (; at < table.count; at++) {
            const Jet2DrawTable::Entry & entry = table.entries[at];
            if ((entry.flags & any_) != 0 && (entry.cameras & cameras_) != 0 && (entry.flags & all_) == all_) break;
        }
        return at;
    }

    // The action found before; the one behind it is looked up now, so that its lines are on their way (its vtable
    // and flags, m_vSomeTranslation's line is read by a few only).
    Action * take() {
        if (found_ >= jet2_draw_table.count) return nullptr;
        Action * action = static_cast<Action *>(jet2_draw_table.entries[found_].action);
        found_ = find(found_ + 1);
        if (found_ < jet2_draw_table.count) JET2_ASK(jet2_draw_table.entries[found_].action);
        return action;
    }

    uint32_t any_, cameras_, all_;
    unsigned generation_ = 0;
    unsigned found_ = 0;
    bool tabled_ = false;
};
