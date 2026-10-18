// xplat audio output (spec M6-D7) on SDL's dummy driver, which needs no sound card: queued frames are counted and
// played out at the device's pace.
#include <doctest/doctest.h>
#include <xplat/xplat.h>

#include <string>
#include <vector>

#include "common/underrun_counter.h"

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


// Spec M18-D5: an underrun is SDL asking the stream for more than it holds once audio has been queued for 2 s, so the
// start of output, before the game's mix clock settles, is not counted.
TEST_CASE("M18-D5: the underrun counter waits for 2 s of queued audio and counts requests beyond the queue") {
    xplat::detail::UnderrunCounter c;
    constexpr uint64_t kSecond = 1'000'000'000;
    c.requested(5 * kSecond, 960);   // nothing queued yet: the device has nothing to run short of
    CHECK(c.underruns() == 0);
    c.queued(10 * kSecond);
    c.queued(11 * kSecond);          // only the first queue starts the 2 s
    c.requested(11 * kSecond, 960);  // 1 s in: still settling
    c.requested(12 * kSecond - 1, 960);
    CHECK(c.underruns() == 0);
    c.requested(12 * kSecond, 0);    // asked for nothing extra: the queue held enough
    c.requested(12 * kSecond, 960);
    c.requested(13 * kSecond, 4);
    CHECK(c.underruns() == 2);
}

TEST_CASE("M18-D5: a freshly opened device has counted no underrun") {
    xplat_audio* audio = xplat_audio_open("dummy", 48000, 2);
    REQUIRE_MESSAGE(audio, xplat_last_error());
    CHECK(xplat_audio_underruns(audio) == 0);
    xplat_audio_close(audio);
    CHECK(xplat_audio_underruns(nullptr) == 0);
}
