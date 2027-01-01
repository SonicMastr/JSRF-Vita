// scenes.h: which gpu.h operations share a libgxm scene, and what a new scene does with pending clears and with the
// depth buffer's contents (load, store, or start from the background values).
#include <doctest.h>

#include "scenes.h"

using namespace jet2::gxm;

namespace {
const float kBlue[4] = {0, 0, 1, 1};
}

TEST_CASE("draws on the same targets share a scene, and a draw without depth joins one with depth") {
    Scenes scenes;
    SurfaceState colour, depth, other;
    CHECK(!scenes.open());
    scenes.begin(&colour, &depth);
    CHECK(scenes.open());
    CHECK(scenes.fits(&colour, &depth));
    CHECK(scenes.fits(&colour, nullptr));   // a 2D overlay: depth is only switched off for it
    CHECK(!scenes.fits(&other, &depth));
    CHECK(!scenes.fits(&colour, &other));
    CHECK(!scenes.fits(nullptr, &depth));
    scenes.end();
    CHECK(!scenes.fits(&colour, &depth));

    scenes.begin(&colour, nullptr);
    CHECK(scenes.fits(&colour, nullptr));
    CHECK(!scenes.fits(&colour, &depth));
}

TEST_CASE("a depth clear before the scene becomes the background values: nothing loaded, the result stored") {
    Scenes scenes;
    SurfaceState colour, depth;
    CHECK(!scenes.clear_colour(&colour, kBlue));   // pending: no scene is open
    CHECK(!scenes.clear_depth(&depth, true, true, 0.25f, 7));
    const SceneStart start = scenes.begin(&colour, &depth);
    CHECK(start.colour_quad);
    CHECK(start.rgba[2] == 1.0f);
    CHECK(!start.depth_quad);
    CHECK(!start.stencil_quad);
    CHECK(!start.load);
    CHECK(start.store);
    CHECK(start.background_depth == 0.25f);
    CHECK(start.background_stencil == 7);
    scenes.end();

    // Once consumed the clear is gone, and the next scene loads what the last stored.
    const SceneStart again = scenes.begin(&colour, &depth);
    CHECK(!again.colour_quad);
    CHECK(again.load);
    CHECK(again.store);
}

TEST_CASE("a clear of only one plane loads the surface and clears that plane with a quad") {
    Scenes scenes;
    SurfaceState colour, depth;
    scenes.begin(&colour, &depth);
    scenes.end();
    CHECK(!scenes.clear_depth(&depth, false, true, 0, 5));
    SceneStart start = scenes.begin(&colour, &depth);
    CHECK(start.load);
    CHECK(start.stencil_quad);
    CHECK(!start.depth_quad);
    CHECK(start.s == 5);

    // Without stored contents there is nothing to keep: background values again.
    Scenes fresh;
    SurfaceState unused;
    fresh.clear_depth(&unused, true, false, 0.5f, 0);
    start = fresh.begin(nullptr, &unused);
    CHECK(!start.load);
    CHECK(!start.depth_quad);
    CHECK(start.background_depth == 0.5f);
}

TEST_CASE("a clear of a target of the open scene is drawn in it; of another target it waits") {
    Scenes scenes;
    SurfaceState colour, depth, other;
    scenes.begin(&colour, &depth);
    CHECK(scenes.clear_colour(&colour, kBlue));
    CHECK(scenes.clear_depth(&depth, true, true, 0, 0));
    CHECK(!colour.pending_colour);
    CHECK(!scenes.clear_colour(&other, kBlue));
    CHECK(other.pending_colour);
}

TEST_CASE("a scene without a depth buffer neither loads nor stores") {
    Scenes scenes;
    SurfaceState colour;
    const SceneStart start = scenes.begin(&colour, nullptr);
    CHECK(!start.load);
    CHECK(!start.store);
}

TEST_CASE("scenes are counted per frame") {
    Scenes scenes;
    SurfaceState a, b;
    scenes.begin(&a, nullptr);
    scenes.end();
    scenes.begin(&b, nullptr);
    scenes.end();
    CHECK(scenes.count() == 2);
    CHECK(scenes.take_count() == 2);
    CHECK(scenes.count() == 0);
}

TEST_CASE("a depth buffer stored with another number of samples a pixel counts as not stored") {
    Scenes scenes;
    SurfaceState colour, depth;
    scenes.begin(&colour, &depth, true);
    scenes.end();
    CHECK(scenes.begin(&colour, &depth, true).load);
    scenes.end();
    SceneStart start = scenes.begin(&colour, &depth, false);
    CHECK_FALSE(start.load);
    CHECK(start.store);
    scenes.end();
    // One plane cleared: with nothing to load its value is the background, and the other plane starts at 0.
    CHECK(!scenes.clear_depth(&depth, true, false, 0.5f, 0));
    start = scenes.begin(&colour, &depth, true);
    CHECK_FALSE(start.load);
    CHECK(start.background_depth == 0.5f);
    CHECK(start.background_stencil == 0);
    CHECK_FALSE(start.depth_quad);
}
