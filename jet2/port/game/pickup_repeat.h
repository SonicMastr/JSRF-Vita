// jet2/port/game: M73, which pickups are played again. Plain C++ over the calls layer's functions, so that
// tests/game/test_pickup_repeat.cpp can give its own.
//
// Two objects make the same calls, matrices apart, when the model, the motion, the light and the meshes they draw are
// equal. An object's calls are "set this word to that value", so a run of equal ones reaches the same state after the
// first: the second starts from that state, but its records may still say a word the first wrote only after its last
// draw, which the device layer then has. So the third of a run is the one kept (calls/repeat.h) and later ones repeat
// it. A refused repeat is made in full and the next one kept: the run goes on, its state is the same.
#pragma once

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../calls/repeat.h"
#include "pickup_repeat_glue.h"

namespace jet2::pickup {

// Summed since the last line.
struct Numbers {
    unsigned lists, objects;
    unsigned repeated;   // played again (or compared, in check mode)
    // made in full, by why:
    unsigned kept, first, second, light, meshes, calls, records, pattern, other, many;
    unsigned differing;   // check mode: the objects that were not as the kept one said
};

// Calls: repeat_ready(), keep_begin(compare), keep_end(world, count, compare), repeat(world, count),
// would(world, count) and differing(), as calls/repeat.h names them.
template <class Calls>
class Decision {
public:
    explicit Decision(Calls& calls) : calls_(calls) {}

    void list_begin() {
        numbers_.lists++;
        end_run();
    }

    void other() {
        numbers_.objects++;
        numbers_.other++;
        end_run();
    }

    int plan(const Jet2PickupObject& object, bool check, Jet2PickupCounts* repeated) {
        numbers_.objects++;
        if (!calls_.repeat_ready()) return full(numbers_.calls);
        // nothing seen: the draw still writes its state, so what was kept is no longer what comes before the next one
        if (object.meshes == 0 || object.meshes > JET2_PICKUP_MESHES) return full(numbers_.many);
        if (!(run_ > 0 && same(object))) {
            const bool was = run_ > 0 && object.model == last_.model && object.motion == last_.motion;
            const bool light_differs = was && object.light != last_.light;
            last_ = object;
            run_ = 1;
            kept_ = never_ = false;
            if (!was) return made(numbers_.first);
            return made(light_differs ? numbers_.light : numbers_.meshes);
        }
        if (run_ < 3) run_++;
        if (never_) return made(numbers_.records);
        if (kept_) {
            const float* world = &object.world[0][0];
            const int status = check ? calls_.would(world, object.meshes) : calls_.repeat(world, object.meshes);
            if (status == JET2_REPEAT_OK) {
                numbers_.repeated++;
                if (check) {
                    calls_.keep_begin(1);
                    return JET2_PICKUP_COMPARE;
                }
                *repeated = counts_;
                return JET2_PICKUP_REPEATED;
            }
            kept_ = false;
            return made(status == JET2_REPEAT_PATTERN ? numbers_.pattern : numbers_.calls);
        }
        if (run_ < 3) return made(numbers_.second);
        calls_.keep_begin(0);
        return JET2_PICKUP_KEEP;
    }

    void drawn(int plan, const Jet2PickupObject& object, const Jet2PickupCounts& made) {
        const bool compare = plan == JET2_PICKUP_COMPARE;
        const int status = calls_.keep_end(&object.world[0][0], object.meshes, compare);
        if (compare) {
            if (status != JET2_REPEAT_OK || made.triangles != counts_.triangles || made.draws != counts_.draws ||
                made.objects != counts_.objects) {
                numbers_.differing++;
                kept_ = false;
            }
            return;
        }
        numbers_.kept++;
        if (status == JET2_REPEAT_OK) {
            kept_ = true;
            counts_ = made;
            return;
        }
        numbers_.kept--;
        if (status == JET2_REPEAT_RECORDS) {
            never_ = true;
            numbers_.records++;
        } else {
            numbers_.calls++;
        }
    }

    const Numbers& numbers() const { return numbers_; }

    unsigned differing() { return numbers_.differing + (calls_.differing() - device_differing_); }

    // The line of the numbers since the last, which it clears.
    void line(char* out, size_t size) {
        const unsigned differ = differing();
        device_differing_ = calls_.differing();
        const Numbers& n = numbers_;
        snprintf(out, size,
                 "m73 pickups: %u lists, %u objects, %u repeated, %u differing; made in full: %u kept, %u first, "
                 "%u second, %u light, %u meshes, %u calls, %u records, %u pattern, %u other, %u many",
                 n.lists, n.objects, n.repeated, differ, n.kept, n.first, n.second, n.light, n.meshes, n.calls,
                 n.records, n.pattern, n.other, n.many);
        numbers_ = Numbers{};
    }

private:
    void end_run() {
        run_ = 0;
        kept_ = never_ = false;
    }

    int full(unsigned& why) {
        why++;
        end_run();
        return JET2_PICKUP_DRAW;
    }
    static int made(unsigned& why) {
        why++;
        return JET2_PICKUP_DRAW;
    }

    bool same(const Jet2PickupObject& object) const {
        return object.model == last_.model && object.motion == last_.motion && object.light == last_.light &&
               object.meshes == last_.meshes &&
               memcmp(object.mesh, last_.mesh, object.meshes * sizeof object.mesh[0]) == 0;
    }

    Calls& calls_;
    Numbers numbers_{};
    Jet2PickupObject last_{};
    Jet2PickupCounts counts_{};
    unsigned run_ = 0;   // the equal objects in a row, up to 3
    bool kept_ = false, never_ = false;
    uint32_t device_differing_ = 0;
};

}  // namespace jet2::pickup
