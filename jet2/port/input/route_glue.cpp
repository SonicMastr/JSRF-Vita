// The route player in the game: once a tick, from the pad read (host/input.cpp's PadState, an edit of input_patches.py),
// it gives the first pad the state its route asks for. The route is the file JET2_ROUTE names (--env JET2_ROUTE=<path>,
// route_file.h); without it the pad is left as it was read. What it sees of the game is below; the walking and steering
// are route_run.cpp's, which knows nothing of the game.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <utility>

#include "host.h"         // HostLog
#include "route_file.h"
#include "route_run.h"

bool HostPlaying();                                  // host/start.cpp: a camera up and no menu
unsigned long HostTicks();                           // host/device.cpp: the ticks of the game's logic so far
// src/JSRF/Player/CPlayer.cpp: the first player; each is 0 while there is none
extern "C" int HostPlayerState(float * f, int * i);
extern "C" int HostPlayerCans(int count);
extern "C" int HostPlayerPlace(const float * at, int angle);
// Added to the game's own files by input_patches.py: the mission that runs, and the first player's camera.
extern "C" int HostRouteMission(int * chapter, int * mission);
extern "C" int HostRouteCamera(int * view_yaw, int * has_kept_yaw);

namespace {

void log_line(void *, const char * line) { HostLog("%s", line); }
bool give_cans(void *, int count) { return HostPlayerCans(count) != 0; }
bool place_player(void *, const float * at, int angle) { return HostPlayerPlace(at, angle) != 0; }

bool read_file(const char * path, std::string & text) {
    std::FILE * file = std::fopen(path, "rb");
    if (!file) return false;
    char part[1024];
    for (size_t got; (got = std::fread(part, 1, sizeof part, file)) > 0;) text.append(part, got);
    std::fclose(file);
    return true;
}

std::unique_ptr<route::Runner> load() {
    const char * path = std::getenv("JET2_ROUTE");
    if (!path || !*path) return nullptr;
    std::string text;
    if (!read_file(path, text)) {
        HostLog("route: cannot read %s; the pad is the player's", path);
        return nullptr;
    }
    route::Route route = route::parse_route(text);
    if (!route.error.empty()) {
        HostLog("route: %s: %s; the pad is the player's", path, route.error.c_str());
        return nullptr;
    }
    HostLog("route: %d steps from %s", static_cast<int>(route.steps.size()), path);
    return std::make_unique<route::Runner>(std::move(route.steps), log_line, nullptr,
                                           route::Requests{give_cans, place_player, nullptr});
}

route::Observation look() {
    route::Observation seen;
    seen.tick = static_cast<uint32_t>(HostTicks());
    seen.has_mission = HostRouteMission(&seen.chapter, &seen.mission) != 0;
    // The number the game gives a mission may carry hundreds (chapter 2's character select is 294), but its file is
    // named by the last two digits (mssn0294.bin; FileManager's readMissionBin takes a digit each, so 925 is mission
    // 25: the comment beside that path in CMission.cpp), and a route names a mission as the disc does.
    seen.mission %= 100;
    seen.playing = HostPlaying();
    float f[5];
    int i[5];
    seen.has_position = HostPlayerState(f, i) != 0;
    if (seen.has_position) {
        seen.x = f[0];
        seen.y = f[1];
        seen.z = f[2];
    }
    int has_kept_yaw = 0;
    seen.has_camera = HostRouteCamera(&seen.view_yaw, &has_kept_yaw) != 0;
    seen.has_kept_yaw = has_kept_yaw != 0;
    return seen;
}

}  // namespace

extern "C" void RoutePad(int port, void * pad) {
    static const std::unique_ptr<route::Runner> runner = load();   // once; without a route this test is all it costs
    if (!runner || port != 0) return;
    route::Pad driven;
    if (runner->drive(look(), driven)) std::memcpy(pad, &driven, sizeof driven);
}
