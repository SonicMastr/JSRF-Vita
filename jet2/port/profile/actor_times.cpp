#include "actor_times.h"

#include <stdio.h>
#include <string.h>

#include <utility>

namespace jet2::profile {

void ActorTimes::reset() {
    memset(entries_, 0, sizeof entries_);
    depth_ = beyond_ = 0;
    phase_ = OTHER;
    frames_ = since_us_ = last_us_ = dropped_ = 0;
    running_ = false;
}

// Open addressing on the key and phase. A full table drops the scope (counted in the report).
ActorTimes::Entry * ActorTimes::lookup(Phase phase, const void * key, bool named) {
    uint32_t slot = (uint32_t)(reinterpret_cast<uintptr_t>(key) >> 2) * 0x9E3779B1u >> 22;
    for (int probe = 0; probe < SLOTS; probe++) {
        Entry & entry = entries_[(slot + probe + phase) % SLOTS];
        if (!entry.used) {
            entry.used = true;
            entry.key = key;
            entry.named = named;
            entry.phase = phase;
            return &entry;
        }
        if (entry.key == key && entry.phase == phase) return &entry;
    }
    dropped_++;
    return nullptr;
}

void ActorTimes::push(Entry * entry, uint32_t now_us) {
    if (depth_ == DEPTH || !entry) {
        beyond_++;
        return;
    }
    open_[depth_++] = { entry, now_us, 0, 0, 0, 0 };
}

void ActorTimes::enter(const void * key, bool named, uint32_t now_us) {
    push(beyond_ || depth_ == DEPTH ? nullptr : lookup(phase_, key, named), now_us);
}

void ActorTimes::enter_phase(Phase phase, const char * name, uint32_t now_us) {
    phase_ = phase;
    Entry * entry = lookup(phase, name, true);
    if (entry) entry->phase_scope = true;
    push(entry, now_us);
}

void ActorTimes::leave(uint32_t now_us) {
    if (beyond_) {
        beyond_--;
        return;
    }
    if (!depth_) return;
    const Open & open = open_[--depth_];
    Entry & entry = *open.entry;
    const uint32_t elapsed = now_us - open.start_us;   // the clock is 32 bits and wraps
    entry.calls++;
    entry.draws += open.draws;
    entry.self_us += (int64_t)elapsed - open.child_us - open.device_us;
    entry.device_us += open.device_us;
    if (entry.frame != frame_) {
        entry.frame = frame_;
        entry.frame_us = 0;
    }
    entry.frame_us += elapsed - open.child_us;
    // Within the measured time: one clock read of its own, what each inner scope costs outside its own time, and the
    // half of each draw's two reads that falls outside the draw's time.
    entry.self_overhead_ns +=
        read_ns_ + (uint64_t)(scope_ns_ > read_ns_ ? scope_ns_ - read_ns_ : 0) * open.children +
        (uint64_t)read_ns_ * open.draws;
    entry.device_overhead_ns += (uint64_t)read_ns_ * open.draws;
    if (depth_) {
        open_[depth_ - 1].child_us += elapsed;
        open_[depth_ - 1].children++;
    }
}

void ActorTimes::leave_phase(uint32_t now_us) {
    int at = depth_ - 1;
    while (at >= 0 && !open_[at].entry->phase_scope) at--;
    if (at < 0) return;
    beyond_ = 0;
    while (depth_ > at) leave(now_us);
    phase_ = OTHER;
}

void ActorTimes::device_draw(uint32_t us) {
    if (!depth_) return;
    open_[depth_ - 1].device_us += us;
    open_[depth_ - 1].draws++;
}

const ActorTimes::Entry * ActorTimes::find(Phase phase, const void * key) const {
    for (const Entry & entry : entries_)
        if (entry.used && entry.phase == phase && entry.key == key) return &entry;
    return nullptr;
}

const ActorTimes::Entry * ActorTimes::find(Phase phase, const char * name) const {
    for (const Entry & entry : entries_)
        if (entry.used && entry.named && entry.phase == phase &&
            strcmp(static_cast<const char *>(entry.key), name) == 0)
            return &entry;
    return nullptr;
}

const ActorTimes::Entry * ActorTimes::phase_entry(Phase phase) const {
    for (const Entry & entry : entries_)
        if (entry.used && entry.phase_scope && entry.phase == phase) return &entry;
    return nullptr;
}

const char * ActorTimes::class_name(const void * vtable) {
    const void * type_info = static_cast<const void * const *>(vtable)[-1];
    if (!type_info) return "(no type information)";   // a class from a unit built without RTTI
    const char * name = static_cast<const char * const *>(type_info)[1];
    while (*name >= '0' && *name <= '9') name++;   // "9CCarGroup": the mangled form begins with the length
    return name;
}

namespace {

double own_ms(const ActorTimes::Entry & entry, uint32_t frames) {
    const double us = entry.self_us - entry.self_overhead_ns / 1000.0;
    return us > 0 ? us / 1000 / frames : 0;
}

double device_ms(const ActorTimes::Entry & entry, uint32_t frames) {
    const double us = entry.device_us - entry.device_overhead_ns / 1000.0;
    return us > 0 ? us / 1000 / frames : 0;
}

}  // namespace

void ActorTimes::report(void (*print)(const char *, void *), void * context) {
    const double f = frames_;
    uint64_t overhead_ns = 0;
    for (const Entry & entry : entries_)
        if (entry.used) overhead_ns += entry.self_overhead_ns + entry.device_overhead_ns;
    const Entry * update = phase_entry(UPDATE);
    char line[200];
    snprintf(line, sizeof line,
             "actors: %u frames, %.2f ticks a frame; a clock read %.2f us, a scope %.2f us, %.2f ms a frame of them "
             "taken out; %u scopes dropped",
             frames_, update ? update->calls / f : 0.0, read_ns_ / 1000.0, scope_ns_ / 1000.0,
             overhead_ns / 1e6 / f, dropped_);
    print(line, context);

    static const char * const NAMES[PHASES] = { "outside the phases", "update", "draw" };
    for (int phase = UPDATE; phase <= PHASES; phase++) {
        const Phase which = (Phase)(phase % PHASES);   // update, draw, then what ran outside both
        static const Entry * sorted[SLOTS];
        int count = 0;
        double total = 0;
        for (const Entry & entry : entries_) {
            if (!entry.used || entry.phase != which) continue;
            const double ms = own_ms(entry, frames_) + device_ms(entry, frames_);
            total += ms;
            int at = count++;
            while (at > 0 && own_ms(*sorted[at - 1], frames_) + device_ms(*sorted[at - 1], frames_) < ms) {
                sorted[at] = sorted[at - 1];
                at--;
            }
            sorted[at] = &entry;
        }
        if (!count) continue;
        snprintf(line, sizeof line, "actors %s: %.2f ms a frame, %d entries", NAMES[which], total, count);
        print(line, context);
        double rest = 0;
        for (int i = 0; i < count; i++) {
            const Entry & entry = *sorted[i];
            const double own = own_ms(entry, frames_), device = device_ms(entry, frames_);
            if (i >= SHOWN && !entry.phase_scope) {
                rest += own + device;
                continue;
            }
            const char * name = entry.phase_scope ? "outside actors and parts"
                                : entry.named      ? static_cast<const char *>(entry.key)
                                                   : class_name(entry.key);
            snprintf(line, sizeof line, "  %5.2f ms (game %.2f, draw calls %.2f), %.1f calls, %.1f draws  %s",
                     own + device, own, device, entry.calls / f, entry.draws / f, name);
            print(line, context);
        }
        if (count > SHOWN) {
            snprintf(line, sizeof line, "  %5.2f ms in the other %d", rest, count - SHOWN);
            print(line, context);
        }
    }
}

void ActorTimes::report_late(uint32_t length_us, void (*print)(const char *, void *), void * context) const {
    constexpr int NAMED = 5;
    constexpr uint32_t LEAST_US = 1000;   // a millisecond; less is not what made the frame late
    static const char * const NAMES[PHASES] = { "outside", "update", "draw" };
    const Entry * largest[NAMED] = {};
    uint32_t total = 0;
    for (const Entry & entry : entries_) {
        if (entry.frame != frame_) continue;
        total += entry.frame_us;
        const Entry * moving = entry.frame_us >= LEAST_US ? &entry : nullptr;
        for (int at = 0; moving && at < NAMED; at++)
            if (!largest[at] || largest[at]->frame_us < moving->frame_us) std::swap(largest[at], moving);
    }
    char line[400];
    int used = snprintf(line, sizeof line, "late frame %.1f ms, %.1f in scopes:", length_us / 1000.0, total / 1000.0);
    for (int at = 0; at < NAMED && largest[at] && used < (int)sizeof line; at++) {
        const Entry & entry = *largest[at];
        const char * name = entry.phase_scope ? "itself"
                            : entry.named      ? static_cast<const char *>(entry.key)
                                               : class_name(entry.key);
        used += snprintf(line + used, sizeof line - used, "%s %s %.40s %.1f", at ? "," : "", NAMES[entry.phase], name,
                         entry.frame_us / 1000.0);
    }
    print(line, context);
}

bool ActorTimes::end_frame(uint32_t now_us, void (*print)(const char *, void *), void * context) {
    if (!running_) {   // the first present only starts the clock
        reset();
        running_ = true;
        since_us_ = last_us_ = now_us;
        return false;
    }
    frames_++;
    const uint32_t length = now_us - last_us_;
    last_us_ = now_us;
    if (late_us_) {
        if (length >= late_us_) report_late(length, print, context);
        frame_++;
        return false;
    }
    // A present inside a scope (a loading screen drawn by an actor) waits: the report starts the counts again, which
    // would lose the open scopes.
    if (depth_ || now_us - since_us_ < 1000000) return false;
    report(print, context);
    reset();   // the costs stay
    running_ = true;
    since_us_ = last_us_ = now_us;
    return true;
}

}  // namespace jet2::profile
