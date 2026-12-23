#include "option.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace jet2::calls {
namespace {

constexpr unsigned long kLeastRingKb = 64, kMostRingKb = 1024;
// What JET2_CALL_RING_KB gives when it is not given (spec M30-D17).
constexpr uint32_t kDefaultRingKb = 512;   // the records of two frames, one of them in flight (M30-D20)

bool given(const char* text) { return text && *text; }

void read_mode(const char* name, Mode& mode, void (*report)(const char*)) {
    if (!strcmp(name, "inline")) mode = Mode::Inline;
    else if (!strcmp(name, "thread")) mode = Mode::Thread;
    else if (!strcmp(name, "check")) mode = Mode::Check;
    else {
        char line[120];
        snprintf(line, sizeof line, "calls: no device thread mode %.40s: inline, thread or check", name);
        report(line);
    }
}

void read_ring_size(const char* text, uint32_t& ring_bytes, void (*report)(const char*)) {
    char line[120];
    char* end = nullptr;
    const unsigned long asked = strtoul(text, &end, 10);
    // strtoul also takes a sign and leading spaces: a count of KB starts with a digit
    if (!isdigit(static_cast<unsigned char>(text[0])) || *end) {
        snprintf(line, sizeof line, "calls: JET2_CALL_RING_KB %.40s is not a number of KB", text);
        report(line);
        return;
    }
    const unsigned long kb = asked < kLeastRingKb ? kLeastRingKb : asked > kMostRingKb ? kMostRingKb : asked;
    if (kb != asked) {
        snprintf(line, sizeof line, "calls: JET2_CALL_RING_KB %.40s: %lu is used (64 to 1024)", text, kb);
        report(line);
    }
    ring_bytes = static_cast<uint32_t>(kb * 1024);
}

}  // namespace

Options read_options(const char* option, const char* environment, const char* ring_kb, void (*report)(const char*)) {
    Options options;
    options.ring_bytes = kDefaultRingKb * 1024;
    const char* mode = given(environment) ? environment : option;
    if (given(mode)) read_mode(mode, options.mode, report);
    if (given(ring_kb)) read_ring_size(ring_kb, options.ring_bytes, report);
    return options;
}

}  // namespace jet2::calls
