// xplat audio output (spec M6-D7) on SDL's dummy driver, which needs no sound card: queued frames are counted and
// played out at the device's pace.
#include <doctest/doctest.h>
#include <xplat/xplat.h>

#include <string>
#include <vector>

TEST_CASE("xplat audio queues frames on the default device and counts what is still to play") {
    xplat_audio* audio = xplat_audio_open("dummy", 48000, 2);   // plays nothing, needs no device
    REQUIRE_MESSAGE(audio, xplat_last_error());
    CHECK(std::string(xplat_audio_device_name(audio)).size() > 0);
    const std::vector<int16_t> silence(48000 * 2, 0);   // one second
    CHECK(xplat_audio_queue(audio, silence.data(), 48000) == 1);
    const uint32_t queued = xplat_audio_queued_frames(audio);
    CHECK(queued > 0);
    CHECK(queued <= 48000);
    xplat_audio_close(audio);
}
