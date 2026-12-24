// Widescreen placement of small draws (host/device.cpp PlaceOf, at most 24 vertices): it runs the draw's vertex program
// on the CPU over every vertex to find where the draw lies, and on the Vita's 16:9 screen most answers are "in the
// middle". These two say when the answer cannot be anything else, so the program need not run.
//
// PlaceOf answers otherwise in two cases only:
//   - stretched or extended over the side bars: a draw across the whole picture, and only of the kinds may_stretch
//     names (the last lines of PlaceOf);
//   - the title screen's parts drawn wholly off the picture, which are moved: a draw with a vertex on the picture is
//     not one (on_picture).
#pragma once

namespace jet2::device {

// textured: stage 0 draws a texture; samples_scene: an enabled stage samples a picture of the scene; full_view: the
// viewport covers the target; transformed: the game gave screen coordinates; lit; menu: a menu is up.
inline bool may_stretch(bool textured, bool samples_scene, bool full_view, bool transformed, bool lit, bool menu) {
    if (textured) return samples_scene;
    return full_view && (transformed || !lit || menu);
}

// True for the view a boost's scene is drawn in (game_patches.py): of its square target, the rows the screen shows (an
// eighth to seven eighths) over the whole width. It counts as a view of the whole target: as wide as the screen's, and
// a fade in it reaches the sides. Any other part of a target does not (character select's second view, in a corner).
inline bool boost_view(unsigned x, unsigned y, unsigned width, unsigned height, unsigned target_width,
                       unsigned target_height) {
    return target_width == target_height && x == 0 && width >= target_width && y * 8 == target_height &&
           height * 4 == target_height * 3;
}

// True when the extent [low, high] of the vertices seen so far overlaps [0, width): more vertices only widen it.
inline bool on_picture(float low, float high, unsigned width) { return low < float(width) && high > 0; }

}  // namespace jet2::device
