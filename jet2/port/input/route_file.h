// A route file (JET2_ROUTE): the steps a player takes, one a line, '#' starting a comment.
//
//   mission <chapter> <mission> [limit <ticks>]   wait until that mission is the one running; a mission is 0 to 99, the
//                                                 two digits of the disc's file (mssn%02d%02d), whatever hundreds the
//                                                 game adds to it (the chapter select of chapter 2 is 294: write 94)
//   playing [limit <ticks>]                       wait until the player is in control (no menu, a camera up)
//   pause <ticks>                                 nothing for that long
//   press <button> [<ticks>]                      hold the button that long (6), then let go
//   jump                                          press a
//   tap <button> until mission <c> <m> [limit <ticks>]
//   tap <button> until playing [limit <ticks>]    press the button once a second until then
//   goto <x> <z> <radius> [y <low> <high>] [tap <button> <every ticks>] [limit <ticks>]
//                                                 steer there; also done when the mission changes (an exit taken);
//                                                 the limit counts only the ticks the player is in control, as a load
//                                                 runs its ticks as fast as it can; tap presses the button on the way,
//                                                 again every so many ticks (tap b 90: a boost whenever one can start)
//   cans <number>                                 the player has at least that many spray cans (a boost takes ten)
//   place <x> <y> <z> <angle>                     the player stands there, on the floor below, looking along the angle
//                                                 (0 to 65535, a whole turn; 0 is +z)
//   wander <ticks> [tap <button> <every ticks>] [limit <ticks>]
//                                                 move about a stage nobody has mapped, for that many ticks in control:
//                                                 skate on; when something holds the player for half a second, turn by
//                                                 a fixed angle until they move again; jump every four seconds. All by
//                                                 ticks and position, nothing random. tap as goto has it
//   end                                           the route is over, the pad's own state passes again
//
// Buttons: a b x y black white lt rt start back up down left right. Times are ticks of the game's logic, 60 a second
// on the Vita.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace route {

constexpr uint32_t PRESS_TICKS = 6;
constexpr uint32_t WAIT_LIMIT = 36000;   // ten minutes: a scene or a load
constexpr uint32_t GOTO_LIMIT = 3600;    // a minute

enum class Kind {
    mission, playing, pause, press, tap_until_mission, tap_until_playing, go_to, cans, place, wander, end
};

// A button of the pad: a bit of Pad::buttons, or an index of Pad::analog (-1 when it is a bit).
struct Button {
    uint16_t bits = 0;
    int analog = -1;
};

struct Step {
    Kind kind = Kind::end;
    int line = 0;                  // of the file, for the log
    std::string text;              // the line without its comment, for the log
    int chapter = 0, mission = 0;  // mission, tap_until_mission
    Button button;                 // press, tap_until_*, go_to and wander with a tap
    uint32_t tap_every = 0;        // go_to, wander: the ticks from one press to the next, 0 for no presses
    uint32_t ticks = 0;            // pause, press: how long; wander: how long in control
    uint32_t limit = 0;            // mission, playing, tap_until_*, go_to: the most ticks the step may take
    float x = 0, z = 0, radius = 0;   // go_to, place
    float y = 0;                   // place
    int angle = 0;                 // place
    int count = 0;                 // cans
    bool has_height = false;       // go_to: the y the player must be between
    float low = 0, high = 0;
};

struct Route {
    std::vector<Step> steps;
    std::string error;   // empty when the file is good; else it names the line
};

Route parse_route(const std::string & text);

}  // namespace route
