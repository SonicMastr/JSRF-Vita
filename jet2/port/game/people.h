// jet2/port/game: the people of a stage (CEffectList, CScatterEffect_MAYBE) walked from a table.
//
// A crowded frame walks each list five times (two Exec walks a tick, three draw loops), and each step loaded a person:
// 204 bytes anywhere in memory, two to four lines of it, mostly to find that the person is too far or out of view and
// nothing is to be done (4.5 ms of a skated frame in the Dogenzaka market, most of it waits). Here each list has a
// table of one line a person with what those tests read, and a person is touched only when its own code runs.
//
// What is in the table and who is right:
// - position and kind are copies: the person's own code alone writes them, and the table is read back after each call of
//   that code. A kind never changes.
// - cameraDistance, flags and visibility are the table's while `behind` is set: the draw found the person not to need
//   drawing and wrote its results here only. They are written into the person before any of its code runs. No other
//   code reads them: CEffectList's walks are the only ones that hold the elements (they hang from `first`, which only
//   these walks and the destructor follow), and the destructors read none of the three.
// - The list itself is linked by the constructor and never changes afterwards; the table is made at the first walk and
//   freed by the destructor.
//
// Not used (the game's own loops run): a list longer than kMost, or no memory.
//
// The includer declares what the game's walks use: D3DVECTOR4, PushMatrix, PopMatrix, SetTranslateTransformedCoord,
// TransformVertex, FAbs and DrawScale.
#pragma once

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "pose_keep.h"

template <class Element>
struct Jet2Person {
    Element * element;
    float position[3];
    float cameraDistance;
    uint32_t flags;
    int visibility;
    uint8_t kind;
    uint8_t behind;
    uint16_t unused;
};

template <class Element>
struct Jet2People {
    static constexpr unsigned kMost = 4096;
    static constexpr unsigned kKinds = 0x31;   // the constructor stops at a kind above 0x30

    unsigned count;
    unsigned shownCount;
    Jet2Person<Element> * people;   // one a line, in the list's order
    uint16_t * shown;               // whom the last draw drew with visibility 2: the second and third loop's

    static_assert(sizeof(void *) != 4 || sizeof(Jet2Person<Element>) == 32, "one line of the cache a person");

    static Jet2People * make(Element * first) {
        unsigned length = 0;
        for (Element * element = first; element != NULL; element = element->next) {
            if (++length > kMost) return nullptr;
        }
        const size_t bytes = sizeof(Jet2People) + 31 + length * (sizeof(Jet2Person<Element>) + sizeof(uint16_t));
        Jet2People * table = static_cast<Jet2People *>(malloc(bytes));
        if (table == nullptr) return nullptr;
        table->count = length;
        table->shownCount = 0;
        const uintptr_t lines = (reinterpret_cast<uintptr_t>(table + 1) + 31) & ~static_cast<uintptr_t>(31);
        table->people = reinterpret_cast<Jet2Person<Element> *>(lines);
        table->shown = reinterpret_cast<uint16_t *>(table->people + length);
        Jet2Person<Element> * person = table->people;
        for (Element * element = first; element != NULL; element = element->next, person++) {
            person->element = element;
            person->kind = static_cast<uint8_t>(element->kind);
            load(*person);
        }
        return table;
    }

    // Exec0Default: the people nearer than `limit` run.
    void update(float limit) {
        for (unsigned i = 0; i < count; i++) {
            Jet2Person<Element> & person = people[i];
            if (person.cameraDistance < limit) run(person, [](Element * element) { element->Update(); });
        }
    }

    // Exec1Default.
    void tryStart(float limit) {
        for (unsigned i = 0; i < count; i++) {
            Jet2Person<Element> & person = people[i];
            if (person.cameraDistance <= limit && (person.flags & 2) == 0 && (person.flags & 1) != 0) {
                run(person, [](Element * element) { element->TryStart(); });
            }
        }
    }

    // The first loop of DrawListDefault. For each person the game's Draw moves to it, asks GetVisibility for its
    // distance and whether it is in view, and draws it when it is started (bit 1 clear) and 2 or 3. The same test is
    // made here from the table, with the game's own matrix routines on the same values, and Draw runs only for those
    // it would draw (it then does the test again itself, with the same outcome).
    //
    // sphereOf(kind): the sphere GetVisibility tests, of the kind's model. inView(sphere): the view volume's answer.
    template <class SphereOf, class InView>
    void draw(SphereOf sphereOf, InView inView) {
        // Filled as kinds are met (`known`). The game's units clear every local (-ftrivial-auto-var-init=zero), which
        // here would be 784 bytes a list a frame.
        __attribute__((uninitialized)) float spheres[kKinds][4];
        bool known[kKinds] = {};
        const float farthest = 400.0f * DrawScale();   // the game reads them for every person; they cannot change here
        const float whole = 300.0f * DrawScale();
        const float close = 50.0f * DrawScale();
        shownCount = 0;
        jet2_pose_keep.begin();
        for (unsigned i = 0; i < count; i++) {
            Jet2Person<Element> & person = people[i];
            if (i + 4 < count) __builtin_prefetch(&people[i + 4]);
            if (!known[person.kind]) {
                const D3DVECTOR4 model = sphereOf(person.kind);
                __builtin_memcpy(spheres[person.kind], &model, sizeof(spheres[0]));
                known[person.kind] = true;
            }
            D3DVECTOR4 sphere;
            __builtin_memcpy(&sphere, spheres[person.kind], sizeof(sphere));
            PushMatrix();
            SetTranslateTransformedCoord(person.position);
            TransformVertex(&sphere.x, &sphere.x);
            PopMatrix();

            // GetVisibility
            const float depth = FAbs(sphere.z);
            uint32_t flags = person.flags;
            if (!(flags & 0x10)) flags = (flags & ~1u) | 0x10;
            int visibility = 0;
            if (depth < farthest && inView(&sphere)) {
                flags |= 1;
                visibility = depth <= 15.0f ? 1 : depth < whole ? 2 : 3;
            }

            if (!(flags & 2) && (visibility == 2 || visibility == 3)) {
                jet2_pose_keep.keep(visibility == 2 && depth <= close);
                PushMatrix();
                run(person, [](Element * element) { element->Draw(); });
                PopMatrix();
                jet2_pose_keep.keep(false);
                if (!(person.flags & 2) && person.visibility == 2) shown[shownCount++] = static_cast<uint16_t>(i);
            } else {
                person.cameraDistance = depth;
                person.flags = flags;
                person.visibility = visibility;
                person.behind = 1;
            }
        }
    }

    // The second loop: the shadows.
    void drawShadows() {
        for (unsigned i = 0; i < shownCount; i++) {
            PushMatrix();
            run(people[shown[i]], [](Element * element) { element->DrawShadow_MAYBE(); });
            PopMatrix();
        }
    }

    // The third loop: the second pass of the near ones. The pose is the first draw's (pose_keep.h).
    void drawSecondPass() {
        const float close = 50.0f * DrawScale();
        for (unsigned i = 0; i < shownCount; i++) {
            Jet2Person<Element> & person = people[shown[i]];
            if (!(person.cameraDistance <= close)) continue;
            PushMatrix();
            run(person, [](Element * element) { element->DrawSecondPass_MAYBE(); });
            PopMatrix();
        }
        jet2_pose_keep.end();
    }

private:
    static void load(Jet2Person<Element> & person) {
        const Element * element = person.element;
        person.position[0] = element->position.x;
        person.position[1] = element->position.y;
        person.position[2] = element->position.z;
        person.cameraDistance = element->cameraDistance;
        person.flags = element->flags;
        person.visibility = element->visibility;
        person.behind = 0;
    }

    // The person's own code: on its own fields, and the table read back from them.
    template <class Code>
    static void run(Jet2Person<Element> & person, Code code) {
        Element * element = person.element;
        if (person.behind) {
            element->cameraDistance = person.cameraDistance;
            element->flags = person.flags;
            element->visibility = person.visibility;
        }
        code(element);
        load(person);
    }
};

// The list's table, made at its first walk and kept in the list's unused field; null: walk as the game does.
template <class Element, class List>
Jet2People<Element> * jet2_people_of(List * list, Element * first) {
    Jet2People<Element> * table =
        reinterpret_cast<Jet2People<Element> *>(static_cast<uintptr_t>(list->unused_0x48));
    if (table == nullptr) {
        table = Jet2People<Element>::make(first);
        list->unused_0x48 = static_cast<decltype(list->unused_0x48)>(reinterpret_cast<uintptr_t>(table));
    }
    return table;
}

template <class List>
auto jet2_people(List * list) {
    return jet2_people_of(list, list->first);
}

template <class List>
void jet2_people_free(List * list) {
    free(reinterpret_cast<void *>(static_cast<uintptr_t>(list->unused_0x48)));
    list->unused_0x48 = 0;
}
