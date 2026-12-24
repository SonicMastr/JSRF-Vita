// The route player's glue (jet2/port/input/route_glue.cpp) with made-up game functions: without JET2_ROUTE the pad is
// left as it was read and nothing of the game is asked for; with a route the pad is the route's. run.sh runs the two
// cases apart, since the glue reads the variable once.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "host.h"
#include "route_pad.h"

namespace {
int s_asked;   // calls of the game's functions
unsigned long s_tick;
std::string s_log;
}

void HostLog(const char * format, ...) {
    char line[512];
    va_list args;
    va_start(args, format);
    std::vsnprintf(line, sizeof line, format, args);
    va_end(args);
    s_log += line;
    s_log += '\n';
}
unsigned long HostTicks() { s_asked++; return s_tick; }
bool HostPlaying() { s_asked++; return true; }
extern "C" int HostPlayerState(float * f, int * i) {
    s_asked++;
    std::memset(f, 0, 5 * sizeof *f);
    std::memset(i, 0, 5 * sizeof *i);
    return 1;
}
extern "C" int HostRouteMission(int * chapter, int * mission) {
    s_asked++;
    *chapter = 2;
    *mission = 294;   // the character select of chapter 2, as the game numbers it: the file is mssn0294
    return 1;
}
extern "C" int HostRouteCamera(int * view_yaw, int * has_kept_yaw) {
    s_asked++;
    *view_yaw = 0;
    *has_kept_yaw = 0;
    return 1;
}
extern "C" int HostPlayerCans(int) { return 1; }
extern "C" int HostPlayerPlace(const float *, int) { return 1; }
extern "C" void RoutePad(int port, void * pad);

static route::Pad some_pad() {
    route::Pad pad = {};
    pad.buttons = 0x0021;
    pad.analog[3] = 200;
    pad.lx = 1234;
    pad.ry = -999;
    return pad;
}

TEST_CASE("without a route the pad is untouched") {
    REQUIRE(std::getenv("JET2_ROUTE") == nullptr);
    route::Pad pad = some_pad(), before = pad;
    for (s_tick = 0; s_tick < 100; s_tick++)
        for (int port = 0; port < 4; port++) RoutePad(port, &pad);
    CHECK(std::memcmp(&pad, &before, sizeof pad) == 0);
    CHECK(s_asked == 0);
    CHECK(s_log.empty());
}

TEST_CASE("with a route the first pad is the route's and the others are left") {
    REQUIRE(std::getenv("JET2_ROUTE") != nullptr);   // "mission 2 94", "pause 2", then "press a 3"
    route::Pad other = some_pad(), before = other;
    RoutePad(1, &other);
    CHECK(std::memcmp(&other, &before, sizeof other) == 0);
    route::Pad pad = some_pad();
    s_tick = 0;
    RoutePad(0, &pad);
    CHECK(pad.buttons == 0);       // the route's pad, not what the pad's own buttons said
    CHECK(pad.analog[3] == 0);
    CHECK(pad.lx == 0);
    for (s_tick = 1; s_tick <= 2; s_tick++) {
        pad = some_pad();
        RoutePad(0, &pad);
    }
    CHECK(pad.analog[0] == 255);   // the press began when the pause was done
    CHECK(s_log.find("route:") != std::string::npos);
}
