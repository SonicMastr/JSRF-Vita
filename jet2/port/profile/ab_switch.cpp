#include "ab_switch.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace jet2::ab {

namespace {
// Constant-initialised, so that a switch of any file may join before this file's constructors ran.
Switch* first = nullptr;
void (*say)(const char*) = nullptr;
bool any_alternates = false, state = true;
uint64_t period_us = 3000000, changed_us = 0;

// Whether the comma-separated list holds the name.
bool listed(const char* list, const char* name) {
    const size_t length = std::strlen(name);
    while (list && *list) {
        const char* end = std::strchr(list, ',');
        const size_t size = end ? static_cast<size_t>(end - list) : std::strlen(list);
        if (size == length && std::strncmp(list, name, size) == 0) return true;
        list = end ? end + 1 : nullptr;
    }
    return false;
}

// What JET2_<NAME> says for a switch that JET2_AB does not list.
bool fixed_value(const char* name, bool otherwise) {
    const char* value = std::getenv(name);
    return value ? std::atoi(value) != 0 : otherwise;
}
}  // namespace

Switch::Switch(const char* name, bool on) : name_(name), default_(on), on_(on), next_(first) { first = this; }

bool Switch::can_be_on() const {
    return listed(std::getenv("JET2_AB"), name_) || fixed_value(name_, default_);
}

void start(void (*log)(const char*)) {
    say = log;
    any_alternates = false;
    state = true;
    changed_us = 0;
    const char* list = std::getenv("JET2_AB");
    const char* seconds = std::getenv("JET2_AB_SECONDS");
    if (seconds && std::atoi(seconds) > 0) period_us = static_cast<uint64_t>(std::atoi(seconds)) * 1000000;
    char line[160];
    for (Switch* s = first; s; s = s->next_) {
        const char* value = std::getenv(s->name_);
        s->alternates_ = listed(list, s->name_);
        s->on_.store(s->alternates_ || fixed_value(s->name_, s->default_), std::memory_order_relaxed);
        any_alternates |= s->alternates_;
        if (!value && !s->alternates_) continue;
        std::snprintf(line, sizeof line, "ab: %s %s", s->name_, s->alternates_ ? "alternates" : s->on() ? "is on" : "is off");
        say(line);
    }
    if (list && !any_alternates) say("ab: JET2_AB names no switch of this program");
}

void frame_end(uint64_t now_us) {
    if (!any_alternates) return;
    if (changed_us == 0) {
        changed_us = now_us;
        say("ab: on");
        return;
    }
    if (now_us - changed_us < period_us) return;
    changed_us = now_us;
    state = !state;
    for (Switch* s = first; s; s = s->next_)
        if (s->alternates_) s->on_.store(state, std::memory_order_relaxed);
    say(state ? "ab: on" : "ab: off");
}

}  // namespace jet2::ab
