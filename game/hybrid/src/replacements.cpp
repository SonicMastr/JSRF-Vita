// The table of game-function replacements (spec M7-D2). Every decompiled function that replaces its original has a
// row, in its area's table under rows/ (spec M12-D9); the host checks each row's bytes and patches a JMP over them
// (host/patch/game_replacements.cpp).
#include "game/hybrid/replacements.h"

#include <cstring>

#include "rows/rows.h"

namespace game {
namespace {

struct AreaTable {
    const char* name;
    std::vector<Replacement> (*rows)();
};

// The areas, in table order.
constexpr AreaTable kAreas[] = {
    {"rng", rows::rng}, {"matrix", rows::matrix}, {"math", rows::math}, {"xapi", rows::xapi}, {"crt", rows::crt},
    {"progress", rows::progress}, {"media", rows::media}, {"graffiti", rows::graffiti},
    {"task", rows::task}, {"text", rows::text},
    {"collision", rows::collision}, {"draw", rows::draw}, {"motion", rows::motion}, {"random", rows::random},
    {"digits", rows::digits}, {"objects", rows::objects}, {"render", rows::render}, {"stage", rows::stage},
    {"model", rows::model},
};

struct Table {
    std::vector<Replacement> rows;
    std::vector<ReplacementArea> areas;
};

const Table& table() {
    static const Table built = [] {
        Table t;
        for (const AreaTable& area : kAreas) {
            const std::vector<Replacement> rows = area.rows();
            t.areas.push_back({area.name, t.rows.size(), rows.size()});
            t.rows.insert(t.rows.end(), rows.begin(), rows.end());
        }
        return t;
    }();
    return built;
}

}  // namespace

const std::vector<Replacement>& replacements() {
    return table().rows;
}

const std::vector<ReplacementArea>& replacement_areas() {
    return table().areas;
}

const Replacement* find_replacement(const char* name) {
    for (const Replacement& r : replacements()) {
        if (std::strcmp(r.name, name) == 0) return &r;
    }
    return nullptr;
}

}  // namespace game
