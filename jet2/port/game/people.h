// jet2/port/game: the people of a stage (CEffectList, CScatterEffect_MAYBE) walked from a table.
//
// A crowded frame walks each list five times (two Exec walks a tick, three draw loops), and each step loaded a person:
// 204 bytes anywhere in memory, two to four lines of it, mostly to find that the person is too far or out of view and
// nothing is to be done (4.5 ms of a skated frame in the Dogenzaka market, most of it waits). Here each list has a
// table with what those tests read, and a person is touched only when its own code runs. The table is one array a
// field: a walk that tests distances loads eight people a line, and the draw's distances are made four at a time.
//
// What is in the table and who is right:
// - position and kind are copies: the person's own code alone writes them, and the table is read back after each call of
//   that code. A kind never changes.
// - distance, flags and the visibility in `ahead` are the table's while `ahead` is not 0: the draw found the person not
//   to need drawing and wrote its results here only. They are written into the person before any of its code runs. No
//   other code reads them: CEffectList's walks are the only ones that hold the elements (they hang from `first`, which
//   only these walks and the destructor follow), and the destructors read none of the three.
// - The list itself is linked by the constructor and never changes afterwards; the table is made at the first walk and
//   freed by the destructor.
//
// Not used (the game's own loops run): a list longer than kMost, or no memory.
//
// The includer declares what the game's walks use: D3DVECTOR4, PushMatrix, PopMatrix, GetCurrentMatrixPointer, FAbs and
// DrawScale.
#pragma once

#include <arm_neon.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "pose_keep.h"

template <class Element>
struct Jet2People {
    static constexpr unsigned kMost = 4096;
    static constexpr unsigned kKinds = 0x31;   // the constructor stops at a kind above 0x30

    unsigned count;
    unsigned slots;        // the arrays' length: `count` rounded up to eights; nobody is in the last ones
    unsigned chosenCount;
    unsigned kindCount;
    Element ** element;    // in the list's order, as all the arrays
    float * x, * y, * z;   // the position
    float * distance;      // cameraDistance
    uint32_t * flags;
    uint8_t * kind;
    uint8_t * ahead;       // 0: the person is right; else kAhead | visibility << 1: the table is
    uint16_t * chosen;     // the people a loop runs, by their place; after the draw, those drawn with visibility 2
    uint8_t kinds[kKinds];   // the kinds that occur

    static constexpr uint8_t kAhead = 1;
    static constexpr uint8_t kNear = 0x80;   // in `ahead`, between the draw's two steps: nearer than the farthest drawn

    static Jet2People * make(Element * first) {
        unsigned length = 0;
        for (Element * at = first; at != NULL; at = at->next) {
            if (++length > kMost) return nullptr;
        }
        const unsigned slots = (length + 7) & ~7u;
        const size_t person = sizeof(Element *) + 4 * sizeof(float) + sizeof(uint32_t) + sizeof(uint16_t) + 2;
        const size_t bytes = sizeof(Jet2People) + 31 + slots * person;
        Jet2People * table = static_cast<Jet2People *>(malloc(bytes));
        if (table == nullptr) return nullptr;
        table->count = length;
        table->slots = slots;
        table->chosenCount = 0;
        table->kindCount = 0;
        const uintptr_t line = (reinterpret_cast<uintptr_t>(table + 1) + 31) & ~static_cast<uintptr_t>(31);
        uint8_t * next = reinterpret_cast<uint8_t *>(line);
        table->element = take<Element *>(next, slots);
        table->x = take<float>(next, slots);
        table->y = take<float>(next, slots);
        table->z = take<float>(next, slots);
        table->distance = take<float>(next, slots);
        table->flags = take<uint32_t>(next, slots);
        table->chosen = take<uint16_t>(next, slots);
        table->kind = take<uint8_t>(next, slots);
        table->ahead = take<uint8_t>(next, slots);
        bool known[kKinds] = {};
        unsigned i = 0;
        for (Element * at = first; at != NULL; at = at->next, i++) {
            table->element[i] = at;
            table->kind[i] = static_cast<uint8_t>(at->kind);
            table->load(i);
            if (!known[at->kind]) {
                known[at->kind] = true;
                table->kinds[table->kindCount++] = static_cast<uint8_t>(at->kind);
            }
        }
        for (; i < slots; i++) {   // the draw's first step works on whole eights
            table->x[i] = table->y[i] = table->z[i] = table->distance[i] = 0;
            table->flags[i] = 0;
            table->kind[i] = table->kind[0];
            table->ahead[i] = 0;
        }
        return table;
    }

    // Exec0Default: the people nearer than `limit` run.
    void update(float limit) {
        chosenCount = 0;
        for (unsigned i = 0; i < count; i++) {
            if (i % 8 == 0) __builtin_prefetch(distance + i + 24);
            if (distance[i] < limit) chosen[chosenCount++] = static_cast<uint16_t>(i);
        }
        for (unsigned n = 0; n < chosenCount; n++) {
            ask(n + 2, chosenCount);
            run(chosen[n], [](Element * person) { person->Update(); });
        }
    }

    // Exec1Default.
    void tryStart(float limit) {
        for (unsigned i = 0; i < count; i++) {
            if (i % 8 == 0) __builtin_prefetch(distance + i + 24);
            if (distance[i] <= limit && (flags[i] & 3) == 1) run(i, [](Element * person) { person->TryStart(); });
        }
    }

    // The first loop of DrawListDefault. For each person the game's Draw moves to it, asks GetVisibility for its
    // distance and whether it is in view, and draws it when it is started (bit 1 clear) and 2 or 3. The same test is
    // made here from the table, by the same operations on the same values, and Draw runs only for those it would draw
    // (it then does the test again itself, with the same outcome). A person's Draw changes no other person, the current
    // matrix or the view volume, so all are tested before the first is drawn.
    //
    // sphereOf(kind): the sphere GetVisibility tests, of the kind's model. inView(sphere): the view volume's answer.
    template <class SphereOf, class InView>
    void draw(SphereOf sphereOf, InView inView) {
        const float farthest = 400.0f * DrawScale();   // the game reads them for every person; they cannot change here
        const float whole = 300.0f * DrawScale();
        const float close = 50.0f * DrawScale();
        chosenCount = 0;
        jet2_pose_keep.begin();

        const float * const matrix = GetCurrentMatrixPointer();
        const float32x4_t row0 = vld1q_f32(matrix), row1 = vld1q_f32(matrix + 4), row2 = vld1q_f32(matrix + 8);
        // Filled for the kinds that occur. The game's units clear every local (-ftrivial-auto-var-init=zero).
        __attribute__((uninitialized)) Sphere spheres[kKinds];
        __attribute__((uninitialized)) float depths[kKinds][2];
        for (unsigned n = 0; n < kindCount; n++) {
            const unsigned k = kinds[n];
            const D3DVECTOR4 model = sphereOf(k);
            Sphere & sphere = spheres[k];
            vst1q_f32(sphere.across, vmulq_f32(vld1q_dup_f32(&model.x), row0));
            vst1q_f32(sphere.rest, vaddq_f32(vmulq_f32(vld1q_dup_f32(&model.y), row1),
                                             vmulq_f32(vld1q_dup_f32(&model.z), row2)));
            sphere.radius = model.w;
        }
        for (unsigned n = 0; n < kindCount; n++) {
            depths[kinds[n]][0] = spheres[kinds[n]].across[2];
            depths[kinds[n]][1] = spheres[kinds[n]].rest[2];
        }
        measure(matrix, depths, farthest);

        for (unsigned i = 0; i < count; i += 4) {
            uint32_t four;
            __builtin_memcpy(&four, ahead + i, sizeof four);
            if (!(four & kNear * 0x01010101u)) continue;
            for (unsigned at = i; at < i + 4 && at < count; at++) {
                if (!(ahead[at] & kNear)) continue;
                const Sphere & sphere = spheres[kind[at]];
                // SetTranslateTransformedCoord(position), then TransformVertex(sphere)
                const float32x4_t moved = vaddq_f32(
                    vaddq_f32(vmulq_f32(vld1q_dup_f32(x + at), row0), vld1q_f32(matrix + 12)),
                    vaddq_f32(vmulq_f32(vld1q_dup_f32(y + at), row1), vmulq_f32(vld1q_dup_f32(z + at), row2)));
                __attribute__((uninitialized)) D3DVECTOR4 seen;
                vst1q_f32(&seen.x, vaddq_f32(vaddq_f32(vld1q_f32(sphere.across), moved), vld1q_f32(sphere.rest)));
                seen.w = sphere.radius;
                int visibility = 0;
                if (inView(&seen)) {
                    flags[at] |= 1;
                    visibility = distance[at] <= 15.0f ? 1 : distance[at] < whole ? 2 : 3;
                }
                ahead[at] = static_cast<uint8_t>(kAhead | visibility << 1);
                if (visibility >= 2 && !(flags[at] & 2)) chosen[chosenCount++] = static_cast<uint16_t>(at);
            }
        }

        const unsigned drawn = chosenCount;
        chosenCount = 0;
        for (unsigned n = 0; n < drawn; n++) {
            const unsigned at = chosen[n];
            ask(n + 2, drawn);
            jet2_pose_keep.keep(ahead[at] == (kAhead | 2 << 1) && distance[at] <= close);
            PushMatrix();
            run(at, [](Element * person) { person->Draw(); });
            PopMatrix();
            jet2_pose_keep.keep(false);
            if (!(flags[at] & 2) && element[at]->visibility == 2) chosen[chosenCount++] = static_cast<uint16_t>(at);
        }
    }

    // The second loop: the shadows.
    void drawShadows() {
        for (unsigned n = 0; n < chosenCount; n++) {
            PushMatrix();
            run(chosen[n], [](Element * person) { person->DrawShadow_MAYBE(); });
            PopMatrix();
        }
    }

    // The third loop: the second pass of the near ones. The pose is the first draw's (pose_keep.h).
    void drawSecondPass() {
        const float close = 50.0f * DrawScale();
        for (unsigned n = 0; n < chosenCount; n++) {
            const unsigned at = chosen[n];
            if (!(distance[at] <= close)) continue;
            PushMatrix();
            run(at, [](Element * person) { person->DrawSecondPass_MAYBE(); });
            PopMatrix();
        }
        jet2_pose_keep.end();
    }

private:
    // A kind's sphere through the current matrix but for the person's place: (across + place) + rest is
    // TransformVertex's (x * row0 + row3) + (y * row1 + z * row2) with the place as row 3.
    struct Sphere {
        float across[4], rest[4];
        float radius;
    };

    template <class Value>
    static Value * take(uint8_t *& next, unsigned length) {
        Value * const array = reinterpret_cast<Value *>(next);
        next += length * sizeof(Value);
        return array;
    }

    // The draw's first step, for every person: the distance, GetVisibility's change of the flags for one not seen, and
    // `ahead` with visibility 0, marked kNear where the distance is below `farthest`. No value goes from NEON to the
    // ARM registers, which a Cortex-A9 waits for: the next step reads the marks from memory.
    void measure(const float * matrix, const float (*depths)[2], float farthest) {
        const float32x4_t row0 = vld1q_dup_f32(matrix + 2), row1 = vld1q_dup_f32(matrix + 6);
        const float32x4_t row2 = vld1q_dup_f32(matrix + 10), row3 = vld1q_dup_f32(matrix + 14);
        const float32x4_t limit = vld1q_dup_f32(&farthest);
        const uint32x4_t asked = vdupq_n_u32(0x10), seen = vdupq_n_u32(1);
        // copies: a byte written to `ahead` may be any of the members, for all that the compiler knows
        const float * const x = this->x, * const y = this->y, * const z = this->z;
        const uint8_t * const kind = this->kind;
        float * const distance = this->distance;
        uint32_t * const flags = this->flags;
        uint8_t * const ahead = this->ahead;
        for (unsigned i = 0, end = slots; i < end; i += 8) {
            __builtin_prefetch(x + i + 24);
            __builtin_prefetch(y + i + 24);
            __builtin_prefetch(z + i + 24);
            __builtin_prefetch(flags + i + 24);
            uint16x4_t closer[2];
            for (unsigned half = 0; half < 2; half++) {
                const unsigned at = i + half * 4;
                float32x4x2_t sphere = {{limit, limit}};   // every lane is loaded over
                sphere = vld2q_lane_f32(depths[kind[at]], sphere, 0);
                sphere = vld2q_lane_f32(depths[kind[at + 1]], sphere, 1);
                sphere = vld2q_lane_f32(depths[kind[at + 2]], sphere, 2);
                sphere = vld2q_lane_f32(depths[kind[at + 3]], sphere, 3);
                const float32x4_t place = vaddq_f32(vaddq_f32(vmulq_f32(vld1q_f32(x + at), row0), row3),
                                                    vaddq_f32(vmulq_f32(vld1q_f32(y + at), row1),
                                                              vmulq_f32(vld1q_f32(z + at), row2)));
                const float32x4_t depth = vabsq_f32(vaddq_f32(vaddq_f32(sphere.val[0], place), sphere.val[1]));
                vst1q_f32(distance + at, depth);
                const uint32x4_t old = vld1q_u32(flags + at);
                vst1q_u32(flags + at, vbslq_u32(vtstq_u32(old, asked), old, vorrq_u32(vbicq_u32(old, seen), asked)));
                closer[half] = vmovn_u32(vcltq_f32(depth, limit));
            }
            const uint8x8_t marks = vand_u8(vmovn_u16(vcombine_u16(closer[0], closer[1])), vdup_n_u8(kNear));
            vst1_u8(ahead + i, vorr_u8(marks, vdup_n_u8(kAhead)));
        }
    }

    // Asks for the lines that its code reads of the person chosen `n`-th of `among`: place, flags, kind, animation.
    void ask(unsigned n, unsigned among) const {
        if (n >= among) return;
        const char * const person = reinterpret_cast<const char *>(element[chosen[n]]);
        for (unsigned line = 0; line < 128; line += 32) __builtin_prefetch(person + line);
    }

    void load(unsigned at) {
        const Element * person = element[at];
        x[at] = person->position.x;
        y[at] = person->position.y;
        z[at] = person->position.z;
        distance[at] = person->cameraDistance;
        flags[at] = person->flags;
        ahead[at] = 0;
    }

    // The person's own code: on its own fields, and the table read back from them.
    template <class Code>
    void run(unsigned at, Code code) {
        Element * const person = element[at];
        if (ahead[at]) {
            person->cameraDistance = distance[at];
            person->flags = flags[at];
            person->visibility = ahead[at] >> 1;
        }
        code(person);
        load(at);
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
