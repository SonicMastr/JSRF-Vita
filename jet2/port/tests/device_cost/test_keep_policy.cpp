#include "doctest.h"

#include <stdint.h>

#include <map>

#include "keep_policy.h"

using jet2::device::KeepPolicy;

TEST_CASE("with room, meshes are looked over every 512 frames as in Jet2") {
    KeepPolicy policy;
    for (unsigned frame = 1; frame <= 1024; frame++) {
        CHECK(policy.may_keep(frame));
        CHECK(policy.age_to_drop(frame, 10u << 20) == (frame % 512 ? 0 : KeepPolicy::kLongAge));
    }
    CHECK(policy.age_to_drop(1536, (24u << 20) + 1) == KeepPolicy::kShortAge);
}

TEST_CASE("a refused mesh ends the keeping for some frames and has the next frame let unused ones go, once") {
    KeepPolicy policy;
    policy.refused(100);
    CHECK_FALSE(policy.may_keep(100));
    CHECK(policy.age_to_drop(101, 30u << 20) == KeepPolicy::kShortAge);
    CHECK(policy.age_to_drop(102, 30u << 20) == 0);
    CHECK_FALSE(policy.may_keep(107));
    CHECK(policy.may_keep(108));
}

TEST_CASE("the frame number's wrap does not hold the keeping back") {
    KeepPolicy policy;
    policy.refused(0xFFFFFFFEu);
    CHECK_FALSE(policy.may_keep(2));
    CHECK(policy.may_keep(6));
}

// A pool of 32 meshes with 23 of the last stage's in it, and a new stage of 20 meshes drawn every frame.
TEST_CASE("a stage that does not fit beside the last one is kept within a second and a half, with few refusals") {
    KeepPolicy policy;
    std::map<int, unsigned> kept;   // mesh -> the frame it was last drawn
    unsigned frame = 1000;
    for (int mesh = 0; mesh < 23; mesh++) kept[mesh] = frame;
    int refusals = 0;
    for (; frame < 1090; frame++) {
        if (const unsigned age = policy.age_to_drop(frame, 0))
            for (auto it = kept.begin(); it != kept.end();) it = frame - it->second > age ? kept.erase(it) : std::next(it);
        for (int mesh = 100; mesh < 120; mesh++) {
            if (auto it = kept.find(mesh); it != kept.end()) it->second = frame;
            else if (!policy.may_keep(frame)) continue;
            else if (kept.size() < 32) kept[mesh] = frame;
            else {
                policy.refused(frame);
                refusals++;
            }
        }
    }
    CHECK(kept.size() == 20);
    CHECK(refusals <= 10);   // one every eighth frame; Jet2's way was 11 every frame
}
