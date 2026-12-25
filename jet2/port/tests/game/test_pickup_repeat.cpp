// Which pickups are played again (game/pickup_repeat.h, spec M73): the first two of a run of like objects are made in
// full, the third is kept, later ones repeat it; anything not equal, or anything the calls layer refuses, is made in
// full.
#include <string>
#include <vector>

#include "../../calls/repeat.h"
#include "../../game/pickup_repeat.h"
#include "doctest.h"

namespace {

// The calls layer as the decision sees it, with what each call answers, and what was asked.
struct FakeCalls {
    int ready = 1, keep_end_status = JET2_REPEAT_OK, repeat_status = JET2_REPEAT_OK;
    uint32_t differing_count = 0;
    std::vector<std::string> asked;

    int repeat_ready() { return ready; }
    void keep_begin(int compare) { asked.push_back(compare ? "compare" : "keep"); }
    int keep_end(const float*, uint32_t count, int compare) {
        asked.push_back((compare ? "compare end " : "keep end ") + std::to_string(count));
        return keep_end_status;
    }
    int repeat(const float*, uint32_t count) {
        asked.push_back("repeat " + std::to_string(count));
        return repeat_status;
    }
    int would(const float*, uint32_t) {
        asked.push_back("would");
        return repeat_status;
    }
    uint32_t differing() { return differing_count; }
};

using Decision = jet2::pickup::Decision<FakeCalls>;

int models[2], motions[2], meshes[3];

Jet2PickupObject object(int model = 0, int motion = 0, uint32_t light = 7, uint32_t count = 2) {
    Jet2PickupObject o{};
    o.model = &models[model];
    o.motion = &motions[motion];
    o.light = light;
    o.meshes = count;
    for (uint32_t i = 0; i < count && i < JET2_PICKUP_MESHES; i++) o.mesh[i] = &meshes[i % 3];
    return o;
}

const Jet2PickupCounts kMade{120, 3, 3};

// One object through the decision, with the draw's counters when it is made in full.
int draw(Decision& decision, const Jet2PickupObject& o, bool check = false, Jet2PickupCounts* added = nullptr) {
    Jet2PickupCounts repeated{};
    const int plan = decision.plan(o, check, &repeated);
    if (plan == JET2_PICKUP_KEEP || plan == JET2_PICKUP_COMPARE) decision.drawn(plan, o, kMade);
    if (added) *added = repeated;
    return plan;
}

}  // namespace

TEST_CASE("pickup repeat: the third of a run is kept, later ones repeat it and count as it did") {
    FakeCalls calls;
    Decision decision(calls);
    decision.list_begin();
    CHECK(draw(decision, object()) == JET2_PICKUP_DRAW);
    CHECK(draw(decision, object()) == JET2_PICKUP_DRAW);
    CHECK(draw(decision, object()) == JET2_PICKUP_KEEP);
    Jet2PickupCounts added{};
    CHECK(draw(decision, object(), false, &added) == JET2_PICKUP_REPEATED);
    CHECK(added.triangles == kMade.triangles);
    CHECK(added.draws == kMade.draws);
    CHECK(added.objects == kMade.objects);
    CHECK(draw(decision, object()) == JET2_PICKUP_REPEATED);
    CHECK(calls.asked == std::vector<std::string>{"keep", "keep end 2", "repeat 2", "repeat 2"});
    const jet2::pickup::Numbers& n = decision.numbers();
    CHECK(n.objects == 5);
    CHECK(n.repeated == 2);
    CHECK(n.kept == 1);
    CHECK(n.first == 1);
    CHECK(n.second == 1);
}

TEST_CASE("pickup repeat: anything not equal starts a new run") {
    FakeCalls calls;
    Decision decision(calls);
    decision.list_begin();
    for (int i = 0; i < 4; i++) draw(decision, object());
    // each differs from the one before in one thing: the model, the motion, the light, the number of meshes, a mesh
    Jet2PickupObject other_mesh = object(1, 1, 8, 1);
    other_mesh.mesh[0] = &meshes[2];
    const Jet2PickupObject changed[] = {object(1), object(1, 1), object(1, 1, 8), object(1, 1, 8, 1), other_mesh};
    for (const Jet2PickupObject& o : changed) {
        CAPTURE(&o - changed);
        CHECK(draw(decision, o) == JET2_PICKUP_DRAW);
        CHECK(draw(decision, o) == JET2_PICKUP_DRAW);
        CHECK(draw(decision, o) == JET2_PICKUP_KEEP);
        CHECK(draw(decision, o) == JET2_PICKUP_REPEATED);
    }
    const jet2::pickup::Numbers& n = decision.numbers();
    CHECK(n.light == 1);
    CHECK(n.meshes == 2);
    CHECK(n.first == 1 + 2);   // a new model or motion
}

TEST_CASE("pickup repeat: another draw, a new list, an object with no mesh or with too many end the run") {
    FakeCalls calls;
    Decision decision(calls);
    decision.list_begin();
    for (int i = 0; i < 4; i++) draw(decision, object());
    SUBCASE("another model's draw") { decision.other(); }
    SUBCASE("a new list") { decision.list_begin(); }
    SUBCASE("nothing seen") { CHECK(draw(decision, object(0, 0, 7, 0)) == JET2_PICKUP_DRAW); }
    SUBCASE("more meshes than are kept") {
        CHECK(draw(decision, object(0, 0, 7, JET2_PICKUP_MESHES + 1)) == JET2_PICKUP_DRAW);
    }
    CHECK(draw(decision, object()) == JET2_PICKUP_DRAW);
    CHECK(draw(decision, object()) == JET2_PICKUP_DRAW);
    CHECK(draw(decision, object()) == JET2_PICKUP_KEEP);
}

TEST_CASE("pickup repeat: a repeat the calls layer refuses is drawn, and the next one kept") {
    FakeCalls calls;
    Decision decision(calls);
    decision.list_begin();
    for (int i = 0; i < 4; i++) draw(decision, object());
    calls.repeat_status = JET2_REPEAT_PATTERN;
    CHECK(draw(decision, object()) == JET2_PICKUP_DRAW);
    CHECK(decision.numbers().pattern == 1);
    calls.repeat_status = JET2_REPEAT_OK;
    CHECK(draw(decision, object()) == JET2_PICKUP_KEEP);
    CHECK(draw(decision, object()) == JET2_PICKUP_REPEATED);
}

TEST_CASE("pickup repeat: a keep refused for its records is not tried again in the run; refused now, it is") {
    FakeCalls calls;
    Decision decision(calls);
    decision.list_begin();
    calls.keep_end_status = JET2_REPEAT_CALLS;
    draw(decision, object());
    draw(decision, object());
    CHECK(draw(decision, object()) == JET2_PICKUP_KEEP);
    CHECK(draw(decision, object()) == JET2_PICKUP_KEEP);
    calls.keep_end_status = JET2_REPEAT_RECORDS;
    CHECK(draw(decision, object()) == JET2_PICKUP_KEEP);
    CHECK(draw(decision, object()) == JET2_PICKUP_DRAW);
    CHECK(draw(decision, object()) == JET2_PICKUP_DRAW);
    CHECK(decision.numbers().records == 3);
    CHECK(draw(decision, object(1)) == JET2_PICKUP_DRAW);   // another run: tried again
    draw(decision, object(1));
    CHECK(draw(decision, object(1)) == JET2_PICKUP_KEEP);
}

TEST_CASE("pickup repeat: no thread mode, nothing is kept") {
    FakeCalls calls;
    calls.ready = 0;
    Decision decision(calls);
    decision.list_begin();
    for (int i = 0; i < 5; i++) CHECK(draw(decision, object()) == JET2_PICKUP_DRAW);
    CHECK(calls.asked.empty());
    CHECK(decision.numbers().calls == 5);
}

TEST_CASE("pickup repeat: check mode makes the object in full and compares it") {
    FakeCalls calls;
    Decision decision(calls);
    decision.list_begin();
    draw(decision, object(), true);
    draw(decision, object(), true);
    CHECK(draw(decision, object(), true) == JET2_PICKUP_KEEP);
    CHECK(draw(decision, object(), true) == JET2_PICKUP_COMPARE);
    CHECK(calls.asked == std::vector<std::string>{"keep", "keep end 2", "would", "compare", "compare end 2"});
    CHECK(decision.numbers().repeated == 1);
    CHECK(decision.differing() == 0);
    calls.keep_end_status = JET2_REPEAT_RECORDS;   // the matrices seen are not the ones drawn with
    CHECK(draw(decision, object(), true) == JET2_PICKUP_COMPARE);
    CHECK(decision.differing() == 1);
    calls.keep_end_status = JET2_REPEAT_OK;
    calls.differing_count = 2;   // the device thread found records unlike the kept ones
    CHECK(decision.differing() == 3);
}

TEST_CASE("pickup repeat: check mode counts a full draw whose counters differ from the kept one's") {
    FakeCalls calls;
    Decision decision(calls);
    decision.list_begin();
    for (int i = 0; i < 3; i++) draw(decision, object(), true);
    Jet2PickupCounts repeated{};
    const int plan = decision.plan(object(), true, &repeated);
    CHECK(plan == JET2_PICKUP_COMPARE);
    decision.drawn(plan, object(), {121, 3, 3});
    CHECK(decision.differing() == 1);
}

TEST_CASE("pickup repeat: the line says the numbers since the last one") {
    FakeCalls calls;
    Decision decision(calls);
    decision.list_begin();
    for (int i = 0; i < 5; i++) draw(decision, object());
    decision.other();
    char line[256];
    decision.line(line, sizeof line);
    CHECK(std::string(line) ==
          "m73 pickups: 1 lists, 6 objects, 2 repeated, 0 differing; made in full: 1 kept, 1 first, 1 second, 0 light, "
          "0 meshes, 0 calls, 0 records, 0 pattern, 1 other, 0 many");
    decision.line(line, sizeof line);
    CHECK(std::string(line) ==
          "m73 pickups: 0 lists, 0 objects, 0 repeated, 0 differing; made in full: 0 kept, 0 first, 0 second, 0 light, "
          "0 meshes, 0 calls, 0 records, 0 pattern, 0 other, 0 many");
}
