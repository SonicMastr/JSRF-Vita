#pragma once
// Window tests on a headless POSIX machine (WSL with SDL built without X11 or Wayland, a CI runner): SDL has no video
// device to make a window on, so a test that needs one says so and skips. Windows always has a desktop, so there a
// window that fails to open is a failure.
#include <doctest/doctest.h>
#include <xplat/xplat.h>

#include <string>

// True, after saying why, when `window` is null on a POSIX build.
inline bool skip_without_video(const xplat_window* window) {
#if defined(_WIN32)
    (void)window;
    return false;
#else
    if (window) return false;
    MESSAGE("skipped, no video device: ", std::string(xplat_last_error()));
    return true;
#endif
}
