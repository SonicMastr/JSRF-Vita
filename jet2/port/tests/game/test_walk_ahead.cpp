// jet2/port/game/walk_ahead.h: a walk asks the cache for the element it met some steps later the last time. The asks
// are recorded here instead of being given to the cache (JET2_ASK), so the tests can say which addresses were asked.
#include <doctest.h>

#include <vector>

static std::vector<const char *> g_asked;
#define JET2_ASK(address) g_asked.push_back(address)
#include "../../game/walk_ahead.h"

namespace {

struct Element {
    char bytes[256];
};

// One pass over the list; what was asked at each step.
template <class Trail>
std::vector<std::vector<const char *>> pass(Trail & trail, const std::vector<Element *> & list) {
    std::vector<std::vector<const char *>> asked;
    unsigned step = 0;
    for (Element * element : list) {
        g_asked.clear();
        trail.meet(step++, element);
        asked.push_back(g_asked);
    }
    return asked;
}

std::vector<const char *> lines_of(const Element * element) {
    return {element->bytes + 4, element->bytes + 52};
}

std::vector<Element *> pointers(std::vector<Element> & elements) {
    std::vector<Element *> list;
    for (Element & element : elements) list.push_back(&element);
    return list;
}

}  // namespace

TEST_CASE("a second pass asks for the element some steps ahead, at the offsets the walk reads") {
    static Jet2Trail<16, 3, 4, 52> trail;
    std::vector<Element> elements(10);
    std::vector<Element *> list = pointers(elements);

    for (const auto & asked : pass(trail, list)) CHECK(asked.empty());   // nothing is known yet

    const auto asked = pass(trail, list);
    for (size_t i = 0; i < list.size(); i++) {
        if (i + 3 < list.size()) CHECK(asked[i] == lines_of(list[i + 3]));
        else CHECK(asked[i].empty());   // the last elements have none ahead
    }
}

TEST_CASE("a list shorter than the distance ahead asks for nothing") {
    static Jet2Trail<16, 6, 4> trail;
    std::vector<Element> elements(4);
    std::vector<Element *> list = pointers(elements);
    for (int i = 0; i < 3; i++) {
        for (const auto & asked : pass(trail, list)) CHECK(asked.empty());
    }
}

TEST_CASE("a changed list only asks for stale addresses once, then for the new ones") {
    static Jet2Trail<16, 2, 0> trail;
    std::vector<Element> elements(8);
    std::vector<Element *> list = pointers(elements);
    pass(trail, list);

    list.erase(list.begin() + 3);          // one element leaves
    Element joined;
    list.insert(list.begin() + 1, &joined);   // and one joins
    pass(trail, list);                     // stale asks are allowed here

    const auto asked = pass(trail, list);
    for (size_t i = 0; i + 2 < list.size(); i++) CHECK(asked[i] == std::vector<const char *>{list[i + 2]->bytes});
}

TEST_CASE("a list longer than the trail still walks, and asks only for elements of the list") {
    static Jet2Trail<8, 3, 0> trail;
    std::vector<Element> elements(30);
    std::vector<Element *> list = pointers(elements);
    pass(trail, list);
    for (const auto & asked : pass(trail, list)) {
        for (const char * address : asked) {
            CHECK(address >= elements.front().bytes);
            CHECK(address <= elements.back().bytes);
        }
    }
}

TEST_CASE("lists that share a walk keep a trail each, by their address") {
    static Jet2Trails<4, Jet2Trail<16, 1, 0>> trails;
    // two list objects 16 bytes apart pick different trails
    alignas(64) static char heads[64];
    CHECK(&trails.of(heads) != &trails.of(heads + 16));
    CHECK(&trails.of(heads) == &trails.of(heads));

    std::vector<Element> a(4), b(4);
    std::vector<Element *> first = pointers(a), second = pointers(b);
    pass(trails.of(heads), first);
    pass(trails.of(heads + 16), second);
    const auto asked = pass(trails.of(heads), first);
    CHECK(asked[0] == std::vector<const char *>{first[1]->bytes});
}

TEST_CASE("a walk of a tree keeps one count through its recursion, from the root's start") {
    static Jet2TreeWalk<Jet2Trail<16, 2, 0>> walk;
    std::vector<Element> elements(7);
    // the order a recursion meets them in
    const std::vector<Element *> order = pointers(elements);

    for (int frame = 0; frame < 3; frame++) {
        walk.start();
        std::vector<std::vector<const char *>> asked;
        for (Element * element : order) {
            g_asked.clear();
            walk.meet(element);
            asked.push_back(g_asked);
        }
        if (frame == 0) continue;
        for (size_t i = 0; i + 2 < order.size(); i++) CHECK(asked[i] == std::vector<const char *>{order[i + 2]->bytes});
    }
}

TEST_CASE("one object's lines are asked at once, and nothing for no object") {
    Element element;
    g_asked.clear();
    jet2_ask<0, 44>(&element);
    CHECK(g_asked == std::vector<const char *>{element.bytes, element.bytes + 44});
    g_asked.clear();
    jet2_ask<0, 44>(nullptr);
    CHECK(g_asked.empty());
}
