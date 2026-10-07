// The PS Vita smoke app's frames and tone (spec M13 §3, M15; apps/vita_smoke/smoke_scene.h), checked on the desktop:
// the frames are valid rhi frames, and drawn by the GLES2 backend (the Vita's) they show the target in the middle and a
// lit square for a held button.
#include <SDL3/SDL.h>
#include <doctest/doctest.h>
#include <rhi/rhi.h>
#include <xplat/xplat.h>

#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

#include "rhi_test_helpers.h"
#include "smoke_scene.h"

namespace {

xplat_pad_state no_buttons() {
    return xplat_pad_state{};
}

// The RGB of pixel (x, y) of a saved probe image.
void bmp_rgb(const std::filesystem::path& file, int x, int y, uint8_t rgb[3]) {
    SDL_Surface* surface = SDL_LoadBMP(file.string().c_str());
    REQUIRE_MESSAGE(surface, SDL_GetError());
    Uint8 a = 0;
    CHECK(SDL_ReadSurfacePixel(surface, x, y, &rgb[0], &rgb[1], &rgb[2], &a));
    SDL_DestroySurface(surface);
}

}  // namespace

TEST_CASE("the smoke frames are valid, and the textures live from the first frame on") {
    rhi::NullBackend backend;
    std::string err;
    xplat_pad_state pad = no_buttons();
    for (uint64_t n = 1; n <= 3; ++n) {
        if (n == 3) pad.buttons = XPLAT_PAD_START;
        const rhi::FrameList frame = smoke::build_frame(n, pad);
        CHECK(rhi::validate(frame) == "");
        CHECK_MESSAGE(backend.execute(frame, err), err);
    }
    CHECK(backend.stats().textures_alive == 3);   // the checker, the target and its depth
    CHECK(backend.stats().last_pass_targets.size() == 2);
    CHECK(backend.stats().last_draws[0].program.combiners);   // pass 1 runs the combiner program
}

TEST_CASE("each pad button is held by its own bit or analog byte") {
    xplat_pad_state pad = no_buttons();
    pad.buttons = XPLAT_PAD_DPAD_LEFT | XPLAT_PAD_BACK;
    pad.analog[XPLAT_PAD_X] = 255;
    pad.analog[XPLAT_PAD_RIGHT_TRIGGER] = 40;   // below a third of the travel: not held
    std::vector<int> held;
    for (int b = 0; b < smoke::kButtonCount; ++b)
        if (smoke::button_held(pad, b)) held.push_back(b);
    // Digital bits 2 (left) and 5 (back), then analog X: square 8 + XPLAT_PAD_X.
    CHECK(held == std::vector<int>{2, 5, 8 + XPLAT_PAD_X});
    CHECK(smoke::button_square_x(0) >= 0);
    CHECK(smoke::button_square_x(smoke::kButtonCount - 1) + smoke::kSquare <= 640);
}

TEST_CASE("the tone is a 440 Hz sine at a quarter of full scale, the same in both channels, and continues") {
    const uint32_t rate = 48000;
    std::vector<int16_t> one(2 * 480);
    double phase = 0.0;
    smoke::fill_tone(one.data(), 480, rate, phase);
    CHECK(one[0] == 0);
    for (size_t i = 0; i < one.size(); i += 2) CHECK(one[i] == one[i + 1]);
    // A quarter period of 440 Hz at 48 kHz is 27.27 frames: frame 27 is near the peak, 8191.75 x sin(2 pi 0.2475).
    CHECK(std::abs(one[2 * 27] - 8190) <= 2);
    CHECK(std::abs(phase - 480.0 * 440.0 / 48000.0 + 4.0) < 1e-9);   // 4.4 cycles, kept in [0, 1)

    // Two calls of 240 frames give the same samples as one of 480.
    std::vector<int16_t> two(2 * 480);
    double split = 0.0;
    smoke::fill_tone(two.data(), 240, rate, split);
    smoke::fill_tone(two.data() + 2 * 240, 240, rate, split);
    CHECK(two == one);
}

TEST_CASE("drawn by the GLES2 backend, the smoke frame shows the target and the held button's square") {
    xplat_window* window = xplat_window_create_ex("jsrf smoke test", 64, 64, XPLAT_WINDOW_HIDDEN | XPLAT_WINDOW_OPENGL_ES);
#if !defined(_WIN32)
    if (!window) {   // a headless POSIX build (SDL with no video driver): nothing to make a window on
        MESSAGE("skipped, no video device: ", xplat_last_error());
        return;
    }
#endif
    REQUIRE_MESSAGE(window, xplat_last_error());
    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / ("jsrf_smoke_test_" + std::to_string(SDL_GetTicksNS()));
    std::filesystem::create_directories(dir);
    rhi::GpuOptions options;
    options.probe_frames = {2};
    options.probe_dir = dir.string();
    std::string err;
    std::unique_ptr<rhi::Backend> backend = rhi::create_gles2_backend(window, options, err);
    if (!backend && !rhi_test::gles2_unavailable(err)) {
        FAIL_CHECK("the GLES2 backend failed on a working driver: " << err);   // our programs, not the machine
    } else if (!backend) {
        const std::string why = "GLES2 unavailable, skipping: " + err;   // no OpenGL ES 2.0 driver here
        MESSAGE(why);
    } else {
        xplat_pad_state pad = no_buttons();
        pad.analog[XPLAT_PAD_A] = 255;
        for (uint64_t n = 1; n <= 2; ++n) CHECK_MESSAGE(backend->execute(smoke::build_frame(n, pad), err), err);
        backend.reset();
        const std::filesystem::path bmp = dir / "frame_2.bmp";
        REQUIRE(std::filesystem::exists(bmp));
        const int a_square = 8 + XPLAT_PAD_A;
        uint8_t got[3], want[3];
        bmp_rgb(bmp, smoke::button_square_x(a_square) + smoke::kSquare / 2, smoke::kButtonSquareY + smoke::kSquare / 2,
                got);
        smoke::button_color(a_square, want);
        CHECK(int(got[0]) == int(want[0]));
        CHECK(int(got[1]) == int(want[1]));
        CHECK(int(got[2]) == int(want[2]));
        uint8_t released[3];
        bmp_rgb(bmp, smoke::button_square_x(0) + smoke::kSquare / 2, smoke::kButtonSquareY + smoke::kSquare / 2,
                released);
        CHECK(int(released[0]) == 64);   // dark grey: (64, 64, 64)
        CHECK(int(released[2]) == 64);
        // The target, sampled back in the middle, shows the combiner's R0 = T0 * V0. Take the point of the spinning
        // quad 0.6 of the way from its centre to its red corner (local (-0.42, 0.42)): its vertex weights are 0.6 red
        // corner, 0.2 green, 0.2 blue, so V0 = (0.6, 0.2, 0.2) and its UV (0.2, 0.2) reads the checker's white texel;
        // the pixel is (153, 51, 51). In frame 2 the quad has turned 0.06 rad, which puts that point at target clip
        // (-0.4444, 0.3941), target pixel (35.6, 38.8) from the top left, and back-buffer pixel (192 + 2 x 35.6,
        // 112 + 2 x 38.8) = (263, 190). A black combiner output, or the target's 0.1 grey clear, fails this.
        uint8_t combined[3];
        bmp_rgb(bmp, 263, 190, combined);
        INFO("got ", int(combined[0]), ",", int(combined[1]), ",", int(combined[2]), ", want about 153,51,51");
        CHECK(std::abs(int(combined[0]) - 153) <= 8);
        CHECK(std::abs(int(combined[1]) - 51) <= 8);
        CHECK(std::abs(int(combined[2]) - 51) <= 8);
    }
    std::error_code ignored;
    std::filesystem::remove_all(dir, ignored);
    xplat_window_destroy(window);
}
