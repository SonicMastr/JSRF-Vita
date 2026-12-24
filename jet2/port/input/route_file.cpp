#include "route_file.h"

#include <cerrno>
#include <cstdlib>

namespace route {
namespace {

// The words of one line, read from the left; a read that cannot be made leaves `failed` set.
class Words {
public:
    explicit Words(const std::string & line) : line_(line) {}

    bool more() { skip(); return at_ < line_.size(); }

    std::string next() {
        skip();
        size_t from = at_;
        while (at_ < line_.size() && !is_space(line_[at_])) at_++;
        if (from == at_) failed = true;
        return line_.substr(from, at_ - from);
    }

    // The next word if it is `wanted`.
    bool take(const char * wanted) {
        size_t back = at_;
        if (more() && next() == wanted) return true;
        at_ = back;
        return false;
    }

    float number() {
        const std::string word = next();
        char * end = nullptr;
        const float value = std::strtof(word.c_str(), &end);
        if (word.empty() || *end != '\0') failed = true;
        return value;
    }

    // A count of something: a whole number, not negative.
    uint32_t count() {
        const std::string word = next();
        char * end = nullptr;
        errno = 0;
        const unsigned long value = std::strtoul(word.c_str(), &end, 10);
        if (word.empty() || word[0] == '-' || *end != '\0' || errno != 0) failed = true;
        return static_cast<uint32_t>(value);
    }

    bool failed = false;

private:
    static bool is_space(char c) { return c == ' ' || c == '\t' || c == '\r'; }
    void skip() { while (at_ < line_.size() && is_space(line_[at_])) at_++; }

    const std::string & line_;
    size_t at_ = 0;
};

bool button_named(const std::string & name, Button & button) {
    static const struct { const char * name; uint16_t bits; int analog; } buttons[] = {
        {"a", 0, 0}, {"b", 0, 1}, {"x", 0, 2}, {"y", 0, 3}, {"black", 0, 4}, {"white", 0, 5}, {"lt", 0, 6},
        {"rt", 0, 7}, {"up", 1, -1}, {"down", 2, -1}, {"left", 4, -1}, {"right", 8, -1}, {"start", 0x10, -1},
        {"back", 0x20, -1},
    };
    for (const auto & entry : buttons) {
        if (name == entry.name) {
            button.bits = entry.bits;
            button.analog = entry.analog;
            return true;
        }
    }
    return false;
}

// The chapter and the mission of a `mission` or `tap ... until mission` step.
bool read_mission(Words & words, Step & step) {
    step.chapter = static_cast<int>(words.count());
    step.mission = static_cast<int>(words.count());
    return step.mission < 100;   // the last two digits, as the disc names its mission files
}

// The `tap <button> <every ticks>` of a step that moves, if the line has one.
bool read_tap(Words & words, Step & step) {
    if (!words.take("tap")) return true;
    if (!button_named(words.next(), step.button)) return false;
    step.tap_every = words.count();
    return step.tap_every > PRESS_TICKS;   // the button must come up between two presses
}

// Reads the line's words into `step`; false when they make no step.
bool parse_step(Words & words, Step & step) {
    const std::string verb = words.next();
    if (verb == "mission") {
        step.kind = Kind::mission;
        if (!read_mission(words, step)) return false;
        step.limit = WAIT_LIMIT;
    } else if (verb == "playing") {
        step.kind = Kind::playing;
        step.limit = WAIT_LIMIT;
    } else if (verb == "pause") {
        step.kind = Kind::pause;
        step.ticks = words.count();
    } else if (verb == "press") {
        step.kind = Kind::press;
        if (!button_named(words.next(), step.button)) return false;
        step.ticks = words.more() ? words.count() : PRESS_TICKS;
    } else if (verb == "jump") {
        step.kind = Kind::press;
        button_named("a", step.button);
        step.ticks = PRESS_TICKS;
    } else if (verb == "tap") {
        if (!button_named(words.next(), step.button) || !words.take("until")) return false;
        if (words.take("mission")) {
            step.kind = Kind::tap_until_mission;
            if (!read_mission(words, step)) return false;
        } else if (words.take("playing")) {
            step.kind = Kind::tap_until_playing;
        } else {
            return false;
        }
        step.limit = WAIT_LIMIT;
    } else if (verb == "goto") {
        step.kind = Kind::go_to;
        step.x = words.number();
        step.z = words.number();
        step.radius = words.number();
        if (step.radius <= 0) return false;
        if (words.take("y")) {
            step.has_height = true;
            step.low = words.number();
            step.high = words.number();
            if (step.low > step.high) return false;
        }
        if (!read_tap(words, step)) return false;
        step.limit = GOTO_LIMIT;
    } else if (verb == "cans") {
        step.kind = Kind::cans;
        step.count = static_cast<int>(words.count());
        step.limit = WAIT_LIMIT;
    } else if (verb == "place") {
        step.kind = Kind::place;
        step.x = words.number();
        step.y = words.number();
        step.z = words.number();
        step.angle = static_cast<int>(words.count());
        step.limit = WAIT_LIMIT;
    } else if (verb == "wander") {
        step.kind = Kind::wander;
        step.ticks = words.count();
        if (step.ticks == 0 || !read_tap(words, step)) return false;
        step.limit = step.ticks + WAIT_LIMIT;   // for a game that never gives control
    } else if (verb == "end") {
        step.kind = Kind::end;
    } else {
        return false;
    }
    if (step.limit != 0 && words.take("limit")) step.limit = words.count();
    return !words.failed && !words.more();
}

}  // namespace

Route parse_route(const std::string & text) {
    Route route;
    size_t from = 0;
    for (int number = 1; from < text.size(); number++) {
        size_t end = text.find('\n', from);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(from, end - from);
        from = end + 1;

        line = line.substr(0, line.find('#'));
        while (!line.empty() && (line.back() == ' ' || line.back() == '\t' || line.back() == '\r')) line.pop_back();
        Words words(line);
        if (!words.more()) continue;

        Step step;
        step.line = number;
        step.text = line;
        if (!parse_step(words, step)) {
            route.steps.clear();
            route.error = "line " + std::to_string(number) + ": not a step: " + line;
            return route;
        }
        route.steps.push_back(step);
    }
    if (route.steps.empty()) route.error = "no steps";
    return route;
}

}  // namespace route
