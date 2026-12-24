// jet2/port/game: CSysColiManager::TestQueryPairs over a table of the queries' masks.
//
// TestQueryPairs hands every pair of collider queries to its test (sphere with sphere, cylinder and box; cylinder
// with cylinder and box; box with box), every tick. A test begins with the masks,
// ((a->mask1 & b->mask2) | (a->mask2 & b->mask1)) != 0, and does nothing at all for a pair that fails them, which most
// pairs of a crowded street do (a car's sphere answers nothing of another car's). Yet each pair was a call that read
// two queries, far apart in memory, and followed one of the lists. Here the lists are read once into a table of the
// masks, and a pair reaches its test only when the masks let it: the same calls in the same order, less the ones that
// returned at once. The lists and the masks do not change while the pairs are tested (a test only appends to the
// results).
//
// A list longer than the table has no table: the caller then walks the lists as the game does.
#pragma once

constexpr unsigned kJet2ColliderQueries = 512;

template <class Query>
struct Jet2ColliderTable {
    struct Entry {
        unsigned mask1;
        unsigned mask2;
        Query * query;
    };
    Entry at[kJet2ColliderQueries];
    unsigned count;
    unsigned any1;   // every mask1 of the list, together
    unsigned any2;

    bool gather(Query * first) {
        count = 0;
        any1 = 0;
        any2 = 0;
        for (Query * query = first; query != nullptr; query = query->next) {
            if (count == kJet2ColliderQueries) return false;
            at[count].mask1 = query->mask1;
            at[count].mask2 = query->mask2;
            at[count].query = query;
            any1 |= query->mask1;
            any2 |= query->mask2;
            count++;
        }
        return true;
    }

    // The entries from `begin` on whose masks answer a's, in the list's order.
    template <class Entry1, class Test>
    void each_from(const Entry1 & a, unsigned begin, Test test) const {
        if (((a.mask1 & any2) | (a.mask2 & any1)) == 0) return;   // no query of the list answers
        for (unsigned i = begin; i < count; i++) {
            if (((a.mask1 & at[i].mask2) | (a.mask2 & at[i].mask1)) != 0) test(at[i].query);
        }
    }
};

// The six kinds of pair in TestQueryPairs' order. False, having done nothing, when a list does not fit the table.
template <class Manager, class Sphere, class Cylinder, class Box>
inline bool jet2_test_pairs(Manager * manager, Sphere * first_sphere, Cylinder * first_cylinder, Box * first_box) {
    static Jet2ColliderTable<Sphere> spheres;
    static Jet2ColliderTable<Cylinder> cylinders;
    static Jet2ColliderTable<Box> boxes;
    if (!spheres.gather(first_sphere) || !cylinders.gather(first_cylinder) || !boxes.gather(first_box)) return false;
    for (unsigned s = 0; s < spheres.count; s++) {
        const auto & a = spheres.at[s];
        spheres.each_from(a, s + 1, [&](Sphere * b) { manager->SphereVsSphere(a.query, b); });
        cylinders.each_from(a, 0, [&](Cylinder * b) { manager->SphereVsCapsule(a.query, b); });
        boxes.each_from(a, 0, [&](Box * b) { manager->SphereVsBox(a.query, b); });
    }
    for (unsigned c = 0; c < cylinders.count; c++) {
        const auto & a = cylinders.at[c];
        cylinders.each_from(a, c + 1, [&](Cylinder * b) { manager->CylinderVsCylinder(a.query, b); });
        boxes.each_from(a, 0, [&](Box * b) { manager->CylinderVsBox(a.query, b); });
    }
    for (unsigned b = 0; b < boxes.count; b++) {
        const auto & a = boxes.at[b];
        boxes.each_from(a, b + 1, [&](Box * other) { manager->BoxVsBox(a.query, other); });
    }
    return true;
}
