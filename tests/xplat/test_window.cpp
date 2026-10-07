// The xplat window (spec M3a §4.5). These tests create real, hidden SDL windows, so they need a desktop session,
// which every Windows machine that builds this project has.
#include <SDL3/SDL.h>
#include <doctest/doctest.h>
#include <xplat/xplat.h>

#include <cstring>

TEST_CASE("xplat_window_create makes a hidden window with a native handle and a title") {
    xplat_window* window = xplat_window_create("jsrf test", 64, 48, 1);
    REQUIRE_MESSAGE(window, xplat_last_error());
    auto* sdl = static_cast<SDL_Window*>(xplat_window_native(window));
    REQUIRE(sdl);
    CHECK(std::strcmp(SDL_GetWindowTitle(sdl), "jsrf test") == 0);
    int w = 0, h = 0;
    SDL_GetWindowSize(sdl, &w, &h);
    CHECK(w == 64);
    CHECK(h == 48);
    CHECK((SDL_GetWindowFlags(sdl) & SDL_WINDOW_HIDDEN) != 0);

    xplat_window_set_title(window, "frame 60");
    CHECK(std::strcmp(SDL_GetWindowTitle(sdl), "frame 60") == 0);
    CHECK(xplat_pump_events() == 1);   // nothing asked it to close
    xplat_window_destroy(window);
}

TEST_CASE("xplat_pump_events reports a close request") {
    xplat_window* window = xplat_window_create("jsrf close test", 32, 32, 1);
    REQUIRE_MESSAGE(window, xplat_last_error());
    auto* sdl = static_cast<SDL_Window*>(xplat_window_native(window));
    // What SDL queues when the user clicks the window's close button.
    SDL_Event close{};
    close.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
    close.window.windowID = SDL_GetWindowID(sdl);
    REQUIRE(SDL_PushEvent(&close));
    CHECK(xplat_pump_events() == 0);
    xplat_window_destroy(window);
}

TEST_CASE("xplat_window_create refuses a non-positive size and says why") {
    CHECK(xplat_window_create("bad", 0, 48, 1) == nullptr);
    CHECK(std::strlen(xplat_last_error()) > 0);
}

TEST_CASE("xplat_window_create_ex makes a window for an OpenGL ES 2.0 context when asked") {
    xplat_window* window = xplat_window_create_ex("jsrf gl test", 32, 32, XPLAT_WINDOW_HIDDEN | XPLAT_WINDOW_OPENGL_ES);
#if !defined(_WIN32)
    if (!window) {   // a headless POSIX build (SDL with no video driver): nothing to make a window on
        MESSAGE("skipped, no video device: ", xplat_last_error());
        return;
    }
#endif
    REQUIRE_MESSAGE(window, xplat_last_error());
    auto* sdl = static_cast<SDL_Window*>(xplat_window_native(window));
    const SDL_WindowFlags flags = SDL_GetWindowFlags(sdl);
    CHECK((flags & SDL_WINDOW_OPENGL) != 0);
    CHECK((flags & SDL_WINDOW_HIDDEN) != 0);
    int profile = 0, major = 0;
    CHECK(SDL_GL_GetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, &profile));
    CHECK(SDL_GL_GetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, &major));
    CHECK(profile == SDL_GL_CONTEXT_PROFILE_ES);   // the Vita's API (rhi's GLES2 backend)
    CHECK(major == 2);
    xplat_window_destroy(window);

    xplat_window* plain = xplat_window_create_ex("jsrf plain test", 32, 32, XPLAT_WINDOW_HIDDEN);
    REQUIRE_MESSAGE(plain, xplat_last_error());
    CHECK((SDL_GetWindowFlags(static_cast<SDL_Window*>(xplat_window_native(plain))) & SDL_WINDOW_OPENGL) == 0);
    xplat_window_destroy(plain);
}
