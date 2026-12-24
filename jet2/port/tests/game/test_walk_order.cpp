// The game's list walks with the asks of jet2/port/game/walk_ahead.h visit the same objects in the same order as
// without them, also when the list changes during the walk. The walks themselves are the game's text, written by
// test_walk_order.py into a folder outside the repository (original.inc: without the edits; patched.inc: with them);
// everything they call is stubbed here. Both sides run on equal lists with equal random changes, frame after frame,
// so that the patched side has a history to take its asks from.
#include <stdint.h>
#include <stdio.h>

#include <random>
#include <string>
#include <vector>

static unsigned long g_asks;
#define JET2_ASK(address) (g_asks++, __builtin_prefetch(address))
#include "../../game/walk_ahead.h"
#include "../../game/draw_table.h"
#include "../../game/draw_sort.h"

typedef uint32_t DWORD;
typedef unsigned int UINT;
#define JET2_ACTOR(action, call) call
#define JET2_SECTION(name, call) call
#define TICK_EVERY(action) ((void)0)
#define __ptr32

static std::vector<int> g_log;       // what the walks did, in order
static std::mt19937 g_random;
static bool g_change;                // whether objects change their lists while being walked
static float g_drawScale = 1.0f;     // changes between walks only, as the options do
static bool g_tick60 = true;

static float DrawScale() { return g_drawScale; }
static void PushMatrix() {}
static void PopMatrix() {}
static void IdentityMatrix() {}
static void SetTranslateTransformedCoord(float *) {}
static unsigned roll(unsigned sides) { return g_random() % sides; }

#define WALK_WORLD(space)                                                                                             \
    namespace space {                                                                                                 \
    typedef enum { eACTFLAG_NONE = 0, eACTFLAG_DELETE = 0x8000 } eACTFLAG;                                            \
    struct CActBase;                                                                                                  \
    struct HostDrawScope { HostDrawScope(CActBase *) {} };                                                            \
    struct Manager {                                                                                                  \
        CActBase * sorted;                                                                                            \
        void initSortDrawList();                                                                                      \
        void InsertDrawSortList(CActBase * action);                                                                   \
        void sortDrawList() {}                                                                                        \
        CActBase * getSortList() { return sorted; }                                                                   \
    };                                                                                                                \
    static Manager g_manager;                                                                                         \
    static Manager * g_lpActMan = &g_manager;                                                                         \
    static std::vector<CActBase *> g_actions;                                                                         \
    static int g_nextId;                                                                                              \
    static bool TickRateEnter(CActBase *) { return true; }                                                            \
    static void TickRateLeave() {}                                                                                    \
    struct CActBase {                                                                                                 \
        int id;                                                                                                       \
        eACTFLAG m_ActFlag;                                                                                           \
        unsigned m_dwDrawChildMask;                                                                                   \
        float m_fZ;                                                                                                   \
        DWORD m_dwZSort;                                                                                              \
        float m_vSomeTranslation[3];                                                                                  \
        CActBase * m_lpParent, * m_lpChild, * m_lpSiblingNext, * m_lpDrawNext, * m_lpZSort;                           \
        /* as the game's destructor, it leaves its parent's children; the memory stays, so that a walk or an ask  \
           that still holds it is harmless in the test */                                                         \
        virtual ~CActBase() {                                                                                         \
            for (CActBase ** at = m_lpParent ? &m_lpParent->m_lpChild : nullptr; at && *at;                           \
                 at = &(*at)->m_lpSiblingNext) {                                                                      \
                if (*at == this) { *at = m_lpSiblingNext; break; }                                                    \
            }                                                                                                         \
        }                                                                                                             \
        static void operator delete(void *) {}                                                                        \
        void step(int what);                                                                                          \
        virtual void Exec0Default() { step(1); }                                                                      \
        virtual void Exec1Default() { step(2); }                                                                      \
        virtual void DrawListDefault(unsigned phase) { g_log.push_back(id * 16 + 3 + phase * 0); drawn(); }           \
        void drawn();                                                                                                 \
        static void deleteActionChild(CActBase *) {}                                                                  \
        void recursiveExec0Default();                                                                                 \
        void recursiveExec1Default();                                                                                 \
        void drawManyDefault(eACTFLAG, int, int, eACTFLAG, unsigned, eACTFLAG, eACTFLAG);                             \
    };                                                                                                                \
    void Manager::initSortDrawList() { sorted = nullptr; }                                                            \
    void Manager::InsertDrawSortList(CActBase * action) {                                                             \
        CActBase ** at = &sorted;                                                                                     \
        while (*at != nullptr && (*at)->m_dwZSort >= action->m_dwZSort) at = &(*at)->m_lpZSort;                       \
        action->m_lpZSort = *at;                                                                                      \
        *at = action;                                                                                                 \
    }                                                                                                                 \
    struct CActMan {                                 /* the radix sort of the draw sort list */                       \
        CActBase * m_lpDrawSortRoot, ** m_lplpDrawSortPtr, * m_lpDrawSortBinRoots[256];                               \
        CActBase ** m_lplpDrawSortBinPtrs[256];                                                                       \
        void SortListSub(DWORD dwSortKeyBitOffset);                                                                   \
    };                                                                                                                \
    static CActMan g_sorter;                                                                                          \
    static CActBase * make(CActBase * parent) {                                                                       \
        CActBase * action = new CActBase();                                                                           \
        action->id = g_nextId++;                                                                                      \
        action->m_ActFlag = (eACTFLAG)(1 | (roll(2) << 1) | (roll(2) << 2));                                          \
        action->m_dwDrawChildMask = 1 + roll(3);                                                                      \
        action->m_fZ = (float)roll(100) - 50.0f;                                                                      \
        action->m_lpParent = parent;                                                                                  \
        g_actions.push_back(action);                                                                                  \
        return action;                                                                                                \
    }                                                                                                                 \
    /* an action joins the end of the draw list or leaves it, as CActMan::InsertDrawList and DeleteDrawList do */     \
    static std::vector<CActBase *> g_drawList;                                                                        \
    static void link() {                                                                                              \
        for (size_t i = 0; i < g_drawList.size(); i++) {                                                              \
            g_drawList[i]->m_lpDrawNext = i + 1 < g_drawList.size() ? g_drawList[i + 1] : nullptr;                    \
        }                                                                                                             \
        jet2_draw_table.changed();                                                                                    \
    }                                                                                                                 \
    void CActBase::drawn() {                                                                                          \
        if (!g_change) return;                                                                                        \
        const unsigned chance = roll(60);                                                                             \
        if (chance == 0 && g_drawList.size() < 600) {                                                                 \
            g_drawList.push_back(make(g_actions[0]));                                                                 \
            link();                                                                                                   \
        } else if (chance == 1) {   /* never the head (the root action stays), nor the one being drawn */             \
            const size_t at = 1 + roll((unsigned)g_drawList.size() - 1);                                              \
            if (g_drawList[at] == this) return;                                                                       \
            g_drawList.erase(g_drawList.begin() + at);                                                                \
            link();                                                                                                   \
        }                                                                                                             \
    }                                                                                                                 \
    void CActBase::step(int what) {                                                                                   \
        g_log.push_back(id * 16 + what);                                                                              \
        if (!g_change || g_actions.size() > 600) return;                                                              \
        const unsigned chance = roll(40);                                                                             \
        if (chance == 0 && m_lpParent != nullptr) {          /* a sibling joins behind this one */                    \
            CActBase * joined = make(m_lpParent);                                                                     \
            joined->m_lpSiblingNext = m_lpSiblingNext;                                                                \
            m_lpSiblingNext = joined;                                                                                 \
        } else if (chance == 1) {                            /* a child joins */                                      \
            CActBase * joined = make(this);                                                                           \
            joined->m_lpSiblingNext = m_lpChild;                                                                      \
            m_lpChild = joined;                                                                                       \
        } else if (chance == 2) {                            /* some action is marked for deletion */                 \
            CActBase * victim = g_actions[roll((unsigned)g_actions.size())];                                          \
            if (victim->m_lpParent != nullptr) victim->m_ActFlag = (eACTFLAG)(victim->m_ActFlag | eACTFLAG_DELETE);   \
        } else if (chance == 3 && m_lpSiblingNext != nullptr) {   /* the next one leaves (and stays in memory) */     \
            m_lpSiblingNext = m_lpSiblingNext->m_lpSiblingNext;                                                       \
        }                                                                                                             \
    }                                                                                                                 \
    }

WALK_WORLD(original)
WALK_WORLD(patched)

// What the edits put around the passes of CActMan::drawMany; the game's own text has nothing there.
struct NoTable { explicit NoTable(void *) {} };
typedef NoTable Table_original;
typedef Jet2DrawTableScope Table_patched;

#define EFFECT_WORLD(space)                                                                                           \
    namespace space {                                                                                                 \
    struct ScratchPad {};                                                                                             \
    static ScratchPad g_scratchPad;                                                                                   \
    struct GLInterface { void SetBlendFunc(int a, int b) { g_log.push_back(-(a * 1000 + b) - 1); } };                 \
    static GLInterface g_gl;                                                                                          \
    static GLInterface * g_pMGameGLInterface = &g_gl;                                                                 \
    struct EffectElement {                                                                                            \
        int id;                                                                                                       \
        unsigned flags;                                                                                               \
        float cameraDistance;                                                                                         \
        int visibility;                                                                                               \
        EffectElement * next;                                                                                         \
        void step(int what) {                                                                                         \
            g_log.push_back(id * 16 + what);                                                                          \
            if (!g_change) return;                                                                                    \
            const unsigned chance = roll(30);                                                                         \
            if (chance == 0 && next != nullptr) next = next->next;                                                    \
            else if (chance == 1) next = new EffectElement{id + 1000, roll(4), (float)roll(900), (int)roll(3), next}; \
            else if (chance == 2 && next != nullptr) next->cameraDistance = (float)roll(900);                         \
        }                                                                                                             \
        void Update() { step(1); }                                                                                    \
        void TryStart() { step(2); }                                                                                  \
        void Draw() { step(3); }                                                                                      \
        void DrawShadow_MAYBE() { step(4); }                                                                          \
        void DrawSecondPass_MAYBE() { step(5); }                                                                      \
    };                                                                                                                \
    struct CEffectList {                                                                                              \
        EffectElement * first;                                                                                        \
        float m_fZ;                                                                                                   \
        void Exec0Default();                                                                                          \
        void Exec1Default();                                                                                          \
        void DrawListDefault(unsigned phase);                                                                         \
    };                                                                                                                \
    }

EFFECT_WORLD(original)
EFFECT_WORLD(patched)

namespace original {
#include "original.inc"
}
namespace patched {
#include "patched.inc"
}

// A tree of actions with a draw list through all of them, built from the random sequence as it stands.
#define BUILD_ACTIONS(space)                                                                              \
    static space::CActBase * build_##space(int count) {                                                  \
        space::g_actions.clear();                                                                        \
        space::g_nextId = 0;                                                                             \
        space::CActBase * root = space::make(nullptr);                                                   \
        for (int i = 1; i < count; i++) {                                                                \
            space::CActBase * parent = space::g_actions[roll(i < 8 ? i : 8)];                            \
            space::CActBase * action = space::make(parent);                                              \
            action->m_lpSiblingNext = parent->m_lpChild;                                                 \
            parent->m_lpChild = action;                                                                  \
        }                                                                                                \
        return root;                                                                                     \
    }                                                                                                    \
    static std::vector<int> actions_##space(unsigned seed, bool change, int frames) {                    \
        g_random.seed(seed);                                                                             \
        g_change = false;                                                                                \
        space::CActBase * root = build_##space(40 + (int)roll(200));                                     \
        g_log.clear();                                                                                   \
        for (int frame = 0; frame < frames; frame++) {                                                   \
            g_change = change;                                                                           \
            root->recursiveExec0Default();                                                               \
            root->recursiveExec1Default();                                                               \
            /* the draw list: every action still there, as it was made */                                \
            std::vector<space::CActBase *> list = space::g_actions;                                      \
            space::g_drawList = list;                                                                    \
            space::link();                                                                               \
            const space::eACTFLAG none = space::eACTFLAG_NONE;                                           \
            for (int camera = 0; camera < 2; camera++) {                                                 \
                Table_##space table(list[0]);                                                            \
                /* drawn in list order, then sorted; no action has the fourth pass's flag */             \
                const int passes[5][2] = {{7, 4}, {0x11, 4}, {2, 0}, {0x20, 0}, {0x14, 1}};              \
                for (const int (&pass)[2] : passes) {                                                    \
                    list[0]->drawManyDefault((space::eACTFLAG)pass[0], 0, 1,                             \
                                             camera ? (space::eACTFLAG)2 : none, 1 + camera,             \
                                             (space::eACTFLAG)pass[1], (space::eACTFLAG)2);              \
                }                                                                                        \
            }                                                                                            \
            /* and outside of the passes, where no table is */                                           \
            list[0]->drawManyDefault((space::eACTFLAG)1, 0, 1, none, 3, none, none);                     \
            g_change = false;                                                                            \
            /* and sorted by depth, as CActMan::sortDrawList does */                                 \
            for (size_t i = 0; i < list.size(); i++) {                                               \
                list[i]->m_dwZSort = roll(4) == 0 ? 7u : (DWORD)g_random();                          \
            }                                                                                        \
            /* a list of none, of one and of all; the sort leaves the end of the list ready for another */\
            const size_t lengths[3] = {0, 1, list.size()};                                           \
            for (size_t length : lengths) {                                                          \
                space::g_sorter.m_lpDrawSortRoot = length ? list[0] : nullptr;                       \
                for (size_t i = 0; i < length; i++) {                                                \
                    list[i]->m_lpZSort = i + 1 < length ? list[i + 1] : nullptr;                     \
                }                                                                                    \
                space::sortDrawListInline(&space::g_sorter);                                         \
                space::CActBase ** end = &space::g_sorter.m_lpDrawSortRoot;                          \
                for (; *end; end = &(*end)->m_lpZSort) g_log.push_back((*end)->id);                  \
                g_log.push_back(end == space::g_sorter.m_lplpDrawSortPtr ? -7 : -8);                 \
            }                                                                                        \
            g_log.push_back(-frame - 1);                                                                 \
            /* a deleted action was freed by the second walk: it is off the list for good */             \
            space::g_actions.clear();                                                                    \
            std::vector<space::CActBase *> alive{root};                                                  \
            for (size_t i = 0; i < alive.size(); i++) {                                                  \
                for (space::CActBase * child = alive[i]->m_lpChild; child != nullptr;                    \
                     child = child->m_lpSiblingNext) {                                                   \
                    alive.push_back(child);                                                              \
                }                                                                                        \
            }                                                                                            \
            space::g_actions = alive;                                                                    \
        }                                                                                                \
        return g_log;                                                                                    \
    }

BUILD_ACTIONS(original)
BUILD_ACTIONS(patched)

#define EFFECTS(space)                                                                                   \
    static std::vector<int> effects_##space(unsigned seed, bool change, int frames) {                    \
        g_random.seed(seed);                                                                             \
        space::CEffectList lists[3] = {};                                                                \
        int id = 0;                                                                                      \
        for (space::CEffectList & list : lists) {                                                        \
            for (int i = 5 + (int)roll(60); i > 0; i--) {                                                \
                list.first = new space::EffectElement{id++, roll(4), (float)roll(900), (int)roll(3),     \
                                                      list.first};                                       \
            }                                                                                            \
        }                                                                                                \
        g_log.clear();                                                                                   \
        for (int frame = 0; frame < frames; frame++) {                                                   \
            g_drawScale = 1.0f + 0.5f * (float)(frame % 3);                                              \
            for (space::CEffectList & list : lists) {                                                    \
                g_change = change;                                                                       \
                list.Exec0Default();                                                                     \
                list.Exec1Default();                                                                     \
                list.DrawListDefault(frame % 5 == 4 ? 7 : 0);                                            \
            }                                                                                            \
            g_log.push_back(-frame - 1);                                                                 \
        }                                                                                                \
        return g_log;                                                                                    \
    }

EFFECTS(original)
EFFECTS(patched)

int main() {
    int failures = 0;
    unsigned long walked = 0;
    for (unsigned seed = 1; seed <= 200; seed++) {
        const bool change = seed % 4 != 0;
        const std::vector<int> expected = actions_original(seed, change, 8);
        const unsigned long before = g_asks;
        const unsigned usedBefore = jet2_draw_table.used;
        const std::vector<int> got = actions_patched(seed, change, 8);
        walked += expected.size();
        if (expected != got) {
            printf("action walks differ for seed %u (%zu steps against %zu)\n", seed, got.size(), expected.size());
            failures++;
        }
        if (g_asks == before) {
            printf("the patched action walks asked for nothing (seed %u)\n", seed);
            failures++;
        }
        if (jet2_draw_table.used == usedBefore) {
            printf("the patched draw passes never took the table (seed %u)\n", seed);
            failures++;
        }
        const std::vector<int> effectsExpected = effects_original(seed, change, 8);
        const unsigned long beforeEffects = g_asks;
        const std::vector<int> effectsGot = effects_patched(seed, change, 8);
        walked += effectsExpected.size();
        if (effectsExpected != effectsGot) {
            printf("effect walks differ for seed %u\n", seed);
            failures++;
        }
        if (g_asks == beforeEffects) {
            printf("the patched effect walks asked for nothing (seed %u)\n", seed);
            failures++;
        }
    }
    printf("walk order: %lu steps compared, %d differences\n", walked, failures);
    return failures != 0;
}
