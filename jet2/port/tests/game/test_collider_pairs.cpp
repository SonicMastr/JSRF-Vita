// jet2/port/game/collider_pairs.h: CSysColiManager::TestQueryPairs hands the same pairs to the same tests in the same
// order, as far as a test does anything: each begins with the masks and returns at once for a pair that fails them (the
// stubs below record a call only when the masks pass, as the six tests of the game's text do, which
// test_collider_pairs.py checks). The function is the game's text, without and with the edit, written by
// test_collider_pairs.py into a folder outside the repository (original.inc and patched.inc).
#include <stdint.h>
#include <stdio.h>

#include <random>
#include <tuple>
#include <vector>

#include "../../game/collider_pairs.h"

typedef unsigned int UINT;

struct ColliderSphereQuery { UINT mask1, mask2; int id; ColliderSphereQuery * next; };
struct ColliderCylinderQuery { UINT mask1, mask2; int id; ColliderCylinderQuery * next; };
struct ColliderBoxQuery { UINT mask1, mask2; int id; ColliderBoxQuery * next; };

typedef std::vector<std::tuple<int, int, int>> Log;   // (test, a, b)
static Log g_log;
static unsigned long g_calls;

#define TEST_STUB(name, kind, A, B)                                                                                   \
    void name(A * a, B * b) {                                                                                         \
        g_calls++;                                                                                                    \
        if (((a->mask1 & b->mask2) | (a->mask2 & b->mask1)) != 0) g_log.emplace_back(kind, a->id, b->id);             \
    }

#define WORLD(space)                                                                                                  \
    namespace space {                                                                                                 \
    struct CSysColiManager {                                                                                          \
        ColliderSphereQuery * colliderSphereQueries;                                                                  \
        ColliderCylinderQuery * colliderCylinderQueries;                                                              \
        ColliderBoxQuery * colliderBoxQueries;                                                                        \
        UINT colliderResultCnt;                                                                                       \
        TEST_STUB(SphereVsSphere, 0, ColliderSphereQuery, ColliderSphereQuery)                                        \
        TEST_STUB(SphereVsCapsule, 1, ColliderSphereQuery, ColliderCylinderQuery)                                     \
        TEST_STUB(SphereVsBox, 2, ColliderSphereQuery, ColliderBoxQuery)                                              \
        TEST_STUB(CylinderVsCylinder, 3, ColliderCylinderQuery, ColliderCylinderQuery)                                \
        TEST_STUB(CylinderVsBox, 4, ColliderCylinderQuery, ColliderBoxQuery)                                          \
        TEST_STUB(BoxVsBox, 5, ColliderBoxQuery, ColliderBoxQuery)                                                    \
        void TestQueryPairs();                                                                                        \
    };                                                                                                                \
    }

WORLD(original)
WORLD(patched)

namespace original {
#include "original.inc"
}
namespace patched {
#include "patched.inc"
}

namespace {

std::mt19937 g_random(20261224);

UINT some_mask(unsigned kinds) {
    // the game's masks are a few bits: mostly one of a handful of values, sometimes nothing or anything
    static const UINT common[] = {0, 1, 2, 3, 0x10, 0x800};
    return g_random() % 16 == 0 ? g_random() : common[g_random() % kinds];
}

template <class Query>
void make(std::vector<Query> & queries, size_t count, unsigned kinds) {
    queries.resize(count);
    const UINT mask1 = some_mask(kinds), mask2 = some_mask(kinds);
    for (size_t i = 0; i < count; i++) {
        const bool alike = g_random() % 3 != 0;   // cars: the same masks over and over
        queries[i] = {alike ? mask1 : some_mask(kinds), alike ? mask2 : some_mask(kinds), (int)i,
                      i + 1 < count ? &queries[i] + 1 : nullptr};
    }
}

}  // namespace

int main() {
    unsigned long pairs = 0, differences = 0, asked_old = 0, asked_new = 0, fell_back = 0;
    for (int round = 0; round < 4000; round++) {
        std::vector<ColliderSphereQuery> spheres;
        std::vector<ColliderCylinderQuery> cylinders;
        std::vector<ColliderBoxQuery> boxes;
        const unsigned kinds = 2 + g_random() % 5;
        const bool long_lists = round % 500 == 0;
        make(spheres, long_lists ? kJet2ColliderQueries + g_random() % 3 : g_random() % 40, kinds);
        make(cylinders, g_random() % 8, kinds);
        make(boxes, round % 1000 == 1 ? kJet2ColliderQueries : g_random() % 40, kinds);
        auto first = [](auto & list) { return list.empty() ? nullptr : &list[0]; };
        original::CSysColiManager before = {first(spheres), first(cylinders), first(boxes), 9};
        patched::CSysColiManager after = {first(spheres), first(cylinders), first(boxes), 9};
        g_log.clear();
        g_calls = 0;
        before.TestQueryPairs();
        const Log expected = g_log;
        asked_old += g_calls;
        g_log.clear();
        g_calls = 0;
        after.TestQueryPairs();
        asked_new += g_calls;
        pairs += expected.size();
        fell_back += spheres.size() > kJet2ColliderQueries;
        if (expected != g_log || before.colliderResultCnt != after.colliderResultCnt) differences++;
    }
    printf("collider pairs: %lu answering pairs compared, %lu differences; tests called %lu times, the original %lu; "
           "%lu rounds with a list too long for the table\n", pairs, differences, asked_new, asked_old, fell_back);
    if (asked_new * 2 > asked_old) {
        printf("the table does not leave tests out\n");
        return 1;
    }
    return differences != 0;
}
