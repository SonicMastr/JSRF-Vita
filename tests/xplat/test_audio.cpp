// xplat audio output (spec M6-D7) on SDL's dummy driver, which needs no sound card: queued frames are counted and
// played out at the device's pace.
#include <doctest/doctest.h>
#include <xplat/xplat.h>

#include <cstdlib>
#include <string>
#include <vector>

TEST_CASE("xplat audio queues frames on the default device and counts what is still to play") {
    // The dummy driver plays nothing and needs no device (SDL's SDL_AUDIO_DRIVER hint, read from the environment).
#ifdef _WIN32
    _putenv_s("SDL_AUDIO_DRIVER", "dummy");
#else
    setenv("SDL_AUDIO_DRIVER", "dummy", 1);
#endif
    xplat_audio* audio = xplat_audio_open(48000, 2);
    REQUIRE_MESSAGE(audio, xplat_last_error());
    CHECK(std::string(xplat_audio_device_name(audio)).size() > 0);
    const std::vector<int16_t> silence(48000 * 2, 0);   // one second
    CHECK(xplat_audio_queue(audio, silence.data(), 48000) == 1);
    const uint32_t queued = xplat_audio_queued_frames(audio);
    CHECK(queued > 0);
    CHECK(queued <= 48000);
    xplat_audio_close(audio);
#ifdef _WIN32
    _putenv_s("SDL_AUDIO_DRIVER", "");
#else
    unsetenv("SDL_AUDIO_DRIVER");
#endif
}
