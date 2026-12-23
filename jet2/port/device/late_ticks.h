// Late ticks: the game's speed apart from the frame rate. The game's logic is 60 ticks a second; when the frames fall
// behind, Jet2's HostSkipDraw (host/device.cpp) runs a tick without drawing it, so the game keeps its speed at a lower
// frame rate. Two things about that are the port's own.
//
// The cap. Jet2 leaves at most logic / 30 - 1 ticks undrawn in a row, one at 60 Hz, so under 30 frames a second the game
// slows down. Here JET2_MAX_TICKS is the ticks of logic a drawn frame may hold.
//
// The flags a draw sets. A draw list marks what it drew ("drawn", "visible", ...); the next tick's steps read the marks
// (a stage object takes part in that tick's collisions only if drawn) and clear them for the next draw. A late tick is
// not drawn, so a step of a late tick must not clear them: the step after then sees what it would have seen had the late
// tick been drawn with the same objects in view. The game's sites are in game/game_patches.py.
//
//  - A tick the game would not draw anyway (CActMan::DrawSkip, the mission hiding a frame, or a draw mode that draws
//    nothing) is the original game's own behaviour: its flags are cleared as ever. The tick after one the mission hid
//    is drawn however late it is (device_patches.py asks hid_last_tick): there are no marks to keep for it, so a late
//    tick there would leave the step after it without any.
//  - Above 60 Hz nothing is kept: there Jet2's HostSkipDraw draws one tick of every 60 Hz frame whatever the delay, so
//    every frame's flags are set.
//
// All of this is the game thread's (HostSkipDraw is, spec M30-D21), in a tick's order: HostSkipDraw, then
// jet2_late_tick_begins, the actions' Exec0 and Exec1, the draw. No locking.
//
// The game's sources include this file, under their own packing: it declares no data they lay out.
#pragma once

namespace jet2::device {

constexpr int DEFAULT_MAX_TICKS = 3;   // full speed down to 20 frames a second
constexpr int HIGHEST_MAX_TICKS = 4;

// JET2_MAX_TICKS's text as a number of ticks, kept within 1 .. HIGHEST_MAX_TICKS; DEFAULT_MAX_TICKS if there is no number.
int max_ticks_of(const char * text);

// Whether HostSkipDraw leaves this tick undrawn: the game is more than a tick behind its clock (`due` is when this
// tick's frame was due on the screen), and the frame to be drawn next does not yet hold all the ticks it may. `skipped`
// counts the ticks left undrawn since the last one drawn.
bool skip_tick(double now, double due, double period, int skipped, int max_ticks);

// The one piece of state: whether the current tick leaves the draws' flags as they are.
class LateTick {
public:
    // Before a tick's actions. late: HostSkipDraw leaves the tick undrawn; whole_frame: the tick is a 60 Hz frame of
    // its own (the logic runs at 60 Hz).
    void begins(bool late, bool whole_frame);
    // The tick turns out to be one the game would not draw either, the original behaviour: the mission hides its frame
    // (CActMan::DrawSkip), or the draw mode draws nothing (CActMan::SetDrawMode).
    void hidden();
    void draws_nothing();
    bool flags_kept() const;
    // Whether the mission hid the tick that ran last: what HostSkipDraw asks before the next one.
    bool hid_last_tick() const;
    // The end of a 60 Hz frame for a flag the game reads as "drawn in the last frame" (Jet2's SeenFrameEnd): bit 0 (drawn
    // in this frame) moves to bit 1 (drawn in the one before). A late tick keeps bit 0 as well.
    int frame_end(int flag) const;

private:
    bool kept_ = false, hidden_ = false;
};

extern LateTick late_tick;

}  // namespace jet2::device

// For the game's sources, which know nothing of the rest (game/game_patches.py).
extern "C" {
void jet2_late_tick_begins(int late, int whole_frame);
void jet2_late_tick_hidden(void);
void jet2_late_tick_draws_nothing(void);
int jet2_flags_kept(void);
int jet2_flag_frame_end(int flag);
}
